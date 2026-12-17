// Sessions: listing, creating and switching, and what happens when the shown one goes away.

// every session on the server, in the arena (-1: the server didn't answer)
static s32 session_list(Arena *arena, SessionInfo **out)
{
    *out = NULL;
    Json *r = rex_call_sync(&app.rex, "session.list", "{}", 5000);
    if (!r)
    {
        return -1;
    }
    const Json *list = json_get(r, "sessions");
    s32 n = json_len(list), i = 0;
    SessionInfo *v = arena_push_array(arena, SessionInfo, n);
    for (const Json *s = list ? list->child : NULL; s; s = s->next, i++)
    {
        copy_text(v[i].id, sizeof v[i].id, json_get_str(s, "session_id", ""));
        copy_text(v[i].label, sizeof v[i].label, json_get_str(s, "label", ""));
    }
    json_free(r);
    *out = v;
    return n;
}

// the session with this name or id: its id (and label); -1 when there is none
static s32 session_find_labeled(const char *name, char *id, u64 n, char *label, u64 ln)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 count = session_list(scratch.arena, &v);
    id[0] = 0;
    for (s32 i = 0; i < count; i++)
    {
        if (!strcmp(v[i].label, name) || !strcmp(v[i].id, name))
        {
            snprintf(id, n, "%s", v[i].id);
            if (label)
            {
                snprintf(label, ln, "%s", v[i].label);
            }
            break;
        }
    }
    scratch_end(scratch);
    return id[0] ? 0 : -1;
}

static s32 session_find_id(const char *name, char *id, u64 n)
{
    return session_find_labeled(name, id, n, NULL, 0);
}

static s32 session_create(const char *label, char *id, u64 n)
{
    Buffer b = {0};
    u8 key[16];
    random_fill(key, sizeof key);
    buffer_append_text(&b, "{\"label\":");
    json_quote_str(&b, label);
    buffer_append_text(&b, ",\"idempotency_key\":\"rextty-");
    for (s32 i = 0; i < 16; i++)
    {
        buffer_printf(&b, "%02x", key[i]);
    }
    buffer_append_text(&b, "\",\"initial_windows\":[{\"layout\":{\"block\":");
    shell_block(&b, NULL, NULL);
    buffer_append_text(&b, "}}]}");
    Json *r = rex_call_sync(&app.rex, "session.create", (char *)b.p, 10000);
    buffer_free(&b);
    if (!r)
    {
        return -1;
    }
    copy_text(id, n, json_get_str(r, "session_id", ""));
    json_free(r);
    return id[0] ? 0 : -1;
}

static void session_drop_state(void)
{
    if (app.focused[0])
    {
        jump_focus_left(app.focused); // (leaving the session: <C-o> comes back to it)
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        normal_pane_gone(app.panes[i]), mark_pane_gone(app.panes[i]), pane_free(app.panes[i]);
    }
    app.pane_count = 0;
    app.divider_count = 0;
    app.float_count = 0;     // (an empty session draws no old float frames)
    app.hist_moving = false; // (a reply that would have cleared it is lost with the connection)
    app.zoomed = false;
    app.minimized_count = 0;
    app.title_count = 0;
    app.tabs = NULL; // (in the view's arena)
    app.tab_count = 0;
    json_free(app.view);
    app.view = NULL;
    if (app.focused[0])
    {
        copy_text(app.previous_focused, sizeof app.previous_focused, app.focused);
    }
    app.active_tab[0] = app.focused[0] = app.previous_tab[0] = 0;
    app.had_windows = app.made_window = false;
    app.view_pending = app.view_again = false;
    app.drag_pane_gen = 0;
    app.drag_div = -1;
}

// A session whose view holds the pane this rextty draws in can't be shown: rextty would draw its own drawing, and
// its keys would reach itself. True (and fail) for one; it leaves the session Rex attached it to.
static bool session_holds_rextty(const char *session_id, const char *label, const Json *view)
{
    if (!app.own_block_id[0] || !view_has_block(view, app.own_block_id))
    {
        return false;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, session_id);
    buffer_append_byte(&b, '}');
    rex_call(&app.rex, "session.detach", (char *)b.p, NULL, NULL);
    buffer_free(&b);
    fail("session %s holds the pane this rextty runs in: name another", label);
    return true;
}

static s32 session_switch(const char *id)
{
    if (!strcmp(id, app.session_id) && app.view)
    {
        return 0;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, id);
    buffer_append_byte(&b, '}');
    Json *r = rex_call_sync(&app.rex, "session.attach", (char *)b.p, 10000);
    buffer_free(&b);
    if (!r)
    {
        return -1;
    }
    const Json *view = json_get(r, "view");
    if (!view || view->type != J_OBJ)
    {
        json_free(r);
        fail("no view of the session");
        return -1;
    }
    if (session_holds_rextty(id, json_get_str(view, "label", id), view))
    {
        json_free(r);
        return -1;
    }
    session_drop_state();
    if (app.session_id[0])
    { // leave the one we showed (its panes pass to the next client in line)
        Buffer d = {0};
        buffer_append_text(&d, "{\"session_id\":");
        json_quote_str(&d, app.session_id);
        buffer_append_byte(&d, '}');
        rex_call(&app.rex, "session.detach", (char *)d.p, NULL, NULL);
        buffer_free(&d);
    }
    copy_text(app.session_id, sizeof app.session_id, id);
    view_apply(json_clone(view));
    json_free(r);
    app_redraw_all();
    config_emit("session_changed");
    return 0;
}

static void session_gone(void)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 n = session_list(scratch.arena, &v);
    if (n < 0)
    { // (couldn't ask: a dropped connection reconnects; don't quit over it)
        notify(true, "can't list the sessions");
        clear_error();
        scratch_end(scratch);
        return;
    }
    for (s32 i = 0; i < n; i++)
    {
        if (!strcmp(v[i].id, app.session_id))
        {
            continue;
        }
        char old[128];
        copy_text(old, sizeof old, app.session_label);
        if (!session_switch(v[i].id))
        {
            notify(false, "session %s ended", old);
            scratch_end(scratch);
            return;
        }
    }
    scratch_end(scratch);
    snprintf(app.exit_msg, sizeof app.exit_msg, "no sessions left");
    app.quit = true;
}

static void session_call(const char *method, const char *extra)
{
    session_call_with(method, extra, NULL, NULL, 0);
}

static void session_call_with(const char *method, const char *extra, RexReply reply, const void *context,
                              u64 context_size)
{
    if (!strncmp(method, "session.focus_", 14))
    {
        app.switch_at = time_now_ms();
        view_switch_note(method + 8);
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, app.session_id);
    if (extra && *extra)
    {
        buffer_append_byte(&b, ',');
        buffer_append_text(&b, extra);
    }
    buffer_append_byte(&b, '}');
    rex_call_with(&app.rex, method, (char *)b.p, reply, NULL, context, context_size);
    buffer_free(&b);
}
