// Attaching: finding or making the session, reconnecting after Rex goes away, and the end.

static s32 app_attach(const char *name, s32 depth)
{
    char id[96] = "";
    if (name && !strncmp(name, "session:", 8))
    { // (an id: that session, whatever its name)
        copy_text(id, sizeof id, name);
    }
    else if (name)
    {
        session_find_id(name, id, sizeof id);
        if (!id[0] && session_create(name, id, sizeof id))
        {
            return -1;
        }
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"event_scope\":\"all\"");
    if (id[0])
    {
        buffer_append_text(&b, ",\"attach_session_ids\":[");
        json_quote_str(&b, id);
        buffer_append_byte(&b, ']');
    }
    buffer_append_text(&b, ",\"data_tickets\":[{\"creator_name\":\"" TERMINAL_CREATOR
                           "\",\"data_ref_id\":\"terminal\",\"subprotocol\":\"rex.data.terminal.v1\"}]}");
    Json *r = rex_call_sync(&app.rex, "session.bootstrap", (char *)b.p, 10000);
    buffer_free(&b);
    if (!r)
    {
        return -1;
    }
    const Json *sel = json_get(r, "selected_session");
    if (!sel || sel->type != J_OBJ)
    {
        const Json *att = json_get(r, "attached_sessions");
        sel = att && att->child ? att->child : NULL;
    }
    if (!sel)
    { // no session at all: make one
        json_free(r);
        if (depth > 0)
        {
            fail("can't attach to a new session");
            return -1;
        }
        return app_attach("default", depth + 1);
    }
    copy_text(app.session_id, sizeof app.session_id, json_get_str(json_get(sel, "session"), "session_id", ""));
    const Json *view = json_get(sel, "view");
    if (!view || view->type != J_OBJ)
    {
        json_free(r);
        fail("no view of the session");
        return -1;
    }
    char selected_label[128];
    copy_text(selected_label, sizeof selected_label, json_get_str(json_get(sel, "session"), "label", app.session_id));
    if (session_holds_rextty(app.session_id, selected_label, view))
    { // (none named: the server's current one is ours; another, if there is one)
        json_free(r);
        char selected[96], other[96] = "";
        copy_text(selected, sizeof selected, app.session_id);
        app.session_id[0] = 0;
        ArenaTemp scratch = scratch_begin(NULL);
        SessionInfo *sessions;
        s32 count = name ? 0 : session_list(scratch.arena, &sessions);
        for (s32 i = 0; i < count && !other[0]; i++)
        {
            if (strcmp(sessions[i].id, selected))
            {
                copy_text(other, sizeof other, sessions[i].id);
            }
        }
        scratch_end(scratch);
        if (!other[0] || depth > 0)
        {
            return -1;
        }
        clear_error();
        return app_attach(other, depth + 1);
    }
    // open streams with the tickets that came along, then ask for the rest
    app.attaching = true;
    hidden_fetch();
    view_apply(json_clone(view));
    for (const Json *t = json_first(r, "data_tickets"); t; t = t->next)
    {
        Pane *pane = pane_by_id(json_get_str(t, "block_id", ""));
        const char *ticket = json_get_str(t, "ticket", NULL);
        if (!pane || pane_is_second(pane) || !ticket || pane->state != PANE_CLOSED || pane->ticket_pending ||
            pane->in_other_tab)
        {
            continue; // (the other tabs' streams open after the shown ones have come: pane_open_next)
        }
        if (pane_open(pane, &app.rex.address, ticket))
        {
            LOG("pane %s: %s", pane->block_id, error_message());
            clear_error();
            pane->retry_at = time_now_ms() + 2000; // (app_tick asks for another ticket)
        }
    }
    app.attaching = false;
    view_relayout();
    json_free(r);
    rex_call(&app.rex, "client.set_label", "{\"label\":\"rextty\"}", NULL, NULL); // (rex do -C rextty ...)
    keymap_fetch();
    activity_fetch();
    return 0;
}

// the connection to the server dropped: try again, and pick up where we were
static void app_start_reconnecting(void)
{
    if (app.session_ended)
    { // (the server closed our session and stopped, as :serverstop does. Reconnecting could start Rex again, by
        // systemd's socket, and make a session of the old name)
        snprintf(app.exit_msg, sizeof app.exit_msg, "session %s ended, and the Rex server stopped", app.session_label);
        app.quit = true;
        return;
    }
    app.reconnecting = true;
    app.reconnect_tries = 0;
    app.reconnect_at = time_now_ms() + 500;
    rex_disconnect(&app.rex);
    app.view_pending = app.view_again = false;
    app.view_run++, app.view_change_count = 0;
    app.bar_dirty = true;
    LOG("rex: lost the connection; reconnecting");
}

static void app_try_reconnect(void)
{
    RexAddress address = app.rex.address;
    if (!address_is_local(&address))
    { // (another rextty tries first: a server that doesn't answer would hold this one)
        s32 result = !app.reconnect_probe.pid && !servers_probe_start(&app.reconnect_probe, address.text)
                         ? -1
                         : servers_probe_result(&app.reconnect_probe);
        clear_error();
        if (result == 0)
        {
            app.reconnect_at = time_now_ms() + SERVER_PROBE_POLL_MS;
            return;
        }
        if (result < 0)
        {
            app.reconnect_at = time_now_ms() + MIN(500.0 * ++app.reconnect_tries, 5000);
            return;
        }
    }
    char label[128], session_id[96];
    copy_text(label, sizeof label, app.session_label[0] ? app.session_label : app.session_id);
    copy_text(session_id, sizeof session_id, app.session_id);
    app.reconnect_tries++;
    app.reconnect_at = time_now_ms() + MIN(500.0 * app.reconnect_tries, 5000);
    if (rex_connect(&app.rex, &address))
    {
        return; // (app.rex.address is kept: tried again next time)
    }
    app.rex.on_event = event_on_rex;
    session_drop_state();
    app.had_windows = false;
    // our session by its id while it lives (another may have its name); a server that restarted without it: one
    // of that name again
    char id[96];
    session_find_id(session_id, id, sizeof id);
    if (app_attach(id[0] ? id : label, 0))
    {
        LOG("rex: reattaching: %s", error_message());
        clear_error();
        rex_disconnect(&app.rex);
        return;
    }
    app.reconnecting = false;
    view_relayout(); // (streams for the panes attach couldn't open: tickets weren't asked for while reconnecting)
    app_redraw_all();
    notify(false, "reconnected");
    autocmd_emit("attached");
}

static void app_leave(void)
{
    static bool left; // (the window can be asked to close more than once)
    if (!left && app.session_id[0])
    {
        left = true;
        autocmd_emit("leaving");
    }
}

static void app_finish(void)
{
    servers_probe_end(&app.reconnect_probe);
    servers_probe_end(&app.switch_probe);
    config_teardown();
    pane_input_forget();
    keymap_free();
    activity_free();
    hidden_free();
    action_ask_free_items();
    picker_close();
    normal_free();
    picker_free_history();
    session_drop_state();
    mark_free(); // (after the panes: their marks keep their lines for the next start)
    arena_release(app.arena);
    app.arena = NULL;
    app.used_buffers = NULL, app.used_buffer_count = app.used_buffer_capacity = 0;
    app.hidden = NULL, app.hidden_count = app.hidden_capacity = 0;
    app.panes = app.kept_panes = NULL, app.divs = NULL, app.titles = NULL, app.activities = NULL;
    app.pane_capacity = app.kept_capacity = app.divider_capacity = app.title_capacity = app.activity_capacity = 0;
    buffer_free(&app.pending_in);
    buffer_free(&key_forward_input);
    screen_free(&app.scr);
    rex_disconnect(&app.rex);
    address_close(&app.rex.address); // (an ssh forward ends with us)
}

static void app_resize(s32 cols, s32 rows, s32 cell_w, s32 cell_h)
{
    if (app.pane_sizes_at)
    {
        app.pane_sizes_at = time_now_ms() + WINDOW_SETTLE_MS;
    }
    cols = MAX(cols, 1), rows = MAX(rows, 1);
    bool same = cols == app.cols && rows == app.rows;
    app.cell_w = cell_w, app.cell_h = cell_h;
    app_claim();
    if (same && app.scr.cur)
    {
        for (s32 i = 0; i < app.pane_count; i++)
        {
            pane_send_resize(app.panes[i]); // (a new cell size alone: programs place images by it)
        }
        return;
    }
    if (app.scr.cur)
    {
        draw_sizes_show(); // (not the first size)
    }
    app.cols = cols, app.rows = rows;
    screen_resize(&app.scr, cols, rows);
    if (app.view)
    {
        view_relayout();
    }
    app.bar_dirty = true;
    if (app.pick.on)
    {
        app.pick.dirty = true;
    }
}

// a program set its title (OSC 0/2): tabs and the host window's title show it
// a pane's terminal reflows to a new size (before: true, then false): what points into its text follows it
static void app_on_pane_resize(Pane *pane, bool before)
{
    if (before)
    {
        normal_resize_begin(pane);
    }
    else
    {
        normal_resize_end(pane);
    }
}

// rows of a pane's history were put above the ones it had: what counts rows from the top follows its text
static void app_on_pane_history(Pane *pane, s32 rows)
{
    normal_history_grew(pane, rows);
}

// a pane's terminal is going: nothing may keep pointers into it
static void app_on_pane_unmirror(Pane *pane)
{
    normal_pane_gone(pane);    // (NORMAL mode's search and selection)
    mark_pane_gone(pane);      // (marks and jumps keep their line's text, to find it in the next terminal)
    frontend_pane_freed(pane); // (the GUI's mouse selection)
}
