// Sessions: listing, creating and switching, and what happens when the shown one goes away.

// every session on the server, in the arena (-1: the server didn't answer)
static s32 session_list(Arena *arena, SessionInfo **out)
{
    return session_list_from(&app.rex, arena, out);
}

static s32 session_list_from(Rex *rex, Arena *arena, SessionInfo **out)
{
    *out = NULL;
    Json *r = rex_call_sync(rex, "session.list", "{}", 5000);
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

static s32 session_index(const SessionInfo *sessions, s32 count, const char *name, s32 *same_name_count)
{
    s32 found = -1;
    *same_name_count = 0;
    for (s32 i = 0; i < count; i++)
    {
        if (!strcmp(sessions[i].id, name))
        { // (an id before a name)
            *same_name_count = 1;
            return i;
        }
        if (!strcmp(sessions[i].label, name))
        {
            found = found < 0 ? i : found;
            ++*same_name_count;
        }
    }
    return found;
}

// the session with this name or id: its id (and label); -1 when there is none, -2 when the server didn't answer
static s32 session_find_labeled(const char *name, char *id, u64 n, char *label, u64 ln)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 count = session_list(scratch.arena, &v);
    id[0] = 0;
    s32 same_name_count, i = session_index(v, count, name, &same_name_count);
    if (i >= 0)
    {
        copy_text(id, n, v[i].id);
        if (label)
        {
            copy_text(label, ln, v[i].label);
        }
    }
    scratch_end(scratch);
    return i >= 0 ? 0 : count < 0 ? -2 : -1;
}

static s32 session_find_id(const char *name, char *id, u64 n)
{
    return session_find_labeled(name, id, n, NULL, 0);
}

static s32 session_find_or_create(const char *name, char *id, u64 n)
{
    s32 found = session_find_id(name, id, n);
    return found == -1 ? session_create(name, id, n) : found; // (no answer isn't "none": two would have the name)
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

static void session_drop_kept(void)
{
    for (s32 i = 0; i < app.kept_count; i++)
    {
        pane_free(app.kept_panes[i]);
    }
    app.kept_count = 0;
    app.kept_session_id[0] = 0;
}

// what is known of the session shown, except its panes, its name and its tabs' names
static void session_forget_view(void)
{
    app.divider_count = 0;
    app.float_count = 0;     // (an empty session draws no old float frames)
    app.hist_moving = false; // (a reply that would have cleared it is lost with the connection)
    app.zoomed = false;
    app.minimized_count = 0;
    app.tabs = NULL; // (in the view's arena)
    app.tab_count = 0;
    json_free(app.view);
    app.view = NULL;
    app.active_tab[0] = app.focused[0] = app.focused_buffer[0] = app.previous_tab[0] = 0;
    app.had_windows = app.made_window = app.session_ended = false;
    app.view_pending = app.view_again = false;
    app.view_run++, app.view_change_count = 0;
    app.hidden_count = 0, app.hidden_coming = false, app.second_view_count = 0;
    view_focus_forget();
    app.drag_pane_gen = 0;
    app.drag_div = -1;
}

static void session_drop_state(void)
{
    if (app.focused[0])
    {
        jump_focus_left(app.focused); // (leaving the session: <C-o> comes back to it)
    }
    session_drop_kept();
    for (s32 i = 0; i < app.pane_count; i++)
    {
        pane_free(app.panes[i]);
    }
    app.pane_count = 0;
    app.title_count = 0;
    session_forget_view();
}

// a request about a whole session (session.detach, session.disown_block: every pane)
static void session_payload(Buffer *b, const char *session_id)
{
    buffer_append_text(b, "{\"session_id\":");
    json_quote_str(b, session_id);
    buffer_append_byte(b, '}');
}

static void session_send(const char *method, const char *session_id)
{
    Buffer b = {0};
    session_payload(&b, session_id);
    rex_call(&app.rex, method, (char *)b.p, NULL);
    buffer_free(&b);
}

// a pane put away with its session: out of sight as another tab's, without the mouse's selection
static void session_keep_pane(Pane *pane)
{
    if (pane->term)
    {
        ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
    }
    frontend_pane_freed(pane); // (the mouse's selection)
    pane->kept = pane->in_other_tab = true;
    pane->w = pane->h = 0;
    pane->owned = pane->lost = false; // (whoever shows it now sets its size)
    pane->asked_w = pane->asked_h = 0;
    pane->resize_redraw_until = 0, pane->resize_applied = false;
}

// a pane of the session gone back to, as it is now; view_apply places it, or drops it if it was closed meanwhile
static void session_restore_pane(Pane *pane)
{
    pane->kept = false;
    pane->dirty = pane->redraw = true;
    pane->retry_at = 0;          // (its stream ended meanwhile: another at once)
    frontend_pane_created(pane); // (the colours may have changed)
    help_on_output(pane);
}

// The panes shown change places with the kept ones: `id`'s come back if they are those, and this session's are kept
// (keep: rextty stays attached to it, and gives up its panes' sizes) or go, and rextty with them.
static void session_swap_panes(const char *id, bool keep)
{
    if (app.kept_session_id[0] && strcmp(app.kept_session_id, id))
    {
        char dropped[96];
        copy_text(dropped, sizeof dropped, app.kept_session_id);
        session_drop_kept();
        session_send("session.detach", dropped);
    }
    Pane **panes = app.panes;
    s32 count = app.pane_count, capacity = app.pane_capacity;
    app.panes = app.kept_panes, app.pane_count = app.kept_count, app.pane_capacity = app.kept_capacity;
    app.last_pane_number = 0; // (the numbers are a session's own)
    app.kept_panes = panes, app.kept_count = 0, app.kept_capacity = capacity;
    app.kept_session_id[0] = 0;
    for (s32 i = 0; i < count; i++)
    {
        if (keep && panes[i]->term && panes[i]->state == PANE_LIVE)
        {
            session_keep_pane(panes[i]);
            app.kept_panes[app.kept_count++] = panes[i];
        }
        else
        {
            pane_free(panes[i]);
        }
    }
    if (app.kept_count)
    {
        copy_text(app.kept_session_id, sizeof app.kept_session_id, app.session_id);
    }
    if (app.session_id[0])
    { // (its panes' sizes pass to the next client in line)
        session_send(app.kept_count ? "session.disown_block" : "session.detach", app.session_id);
    }
}

// A session whose view holds the pane this rextty draws in can't be shown: rextty would draw its own drawing, and
// its keys would reach itself. True (and fail) for one; it leaves the session Rex attached it to.
static bool session_holds_rextty(const char *session_id, const char *label, const Json *view)
{
    if (!app.own_block_id[0] || !view_has_block(view, app.own_block_id))
    {
        return false;
    }
    session_send("session.detach", session_id);
    fail("session %s holds the buffer this rextty runs in: name another", label);
    return true;
}

// how long the old session's picture stays at most while the new one's focused pane comes (else a blank screen flashes)
#define SESSION_HOLD_MS 100.0

// keep: this session's terminals stay, for going back (not when it has ended)
static s32 session_switch_from(const char *id, bool keep)
{
    if (!strcmp(id, app.session_id) && app.view)
    {
        return 0;
    }
    Buffer b = {0};
    session_payload(&b, id);
    app.switch_at = time_now_ms(), app.switch_shown = false;
    view_switch_note("session");
    s64 hidden_request_id = hidden_ask(id); // (before attaching: one wait for the two answers)
    Json *r = rex_call_sync(&app.rex, "session.attach", (char *)b.p, 10000);
    buffer_free(&b);
    if (!r)
    {
        return -1;
    }
    view_switch_note("attached");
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
    if (app.focused[0])
    {
        jump_focus_left(app.focused); // (<C-o> comes back to it)
    }
    normal_leave_pane(); // (while its pane is still one of this session's)
    app.session_id[0] ? session_swap_panes(id, keep) : session_drop_state();
    session_forget_view();
    copy_text(app.previous_session, sizeof app.previous_session, keep ? app.session_id : ""); // (not kept: it ended)
    copy_text(app.session_id, sizeof app.session_id, id);
    for (s32 i = 0; i < app.pane_count; i++)
    {
        session_restore_pane(app.panes[i]); // (they are this session's from here on: requests name it)
    }
    hidden_take(hidden_request_id);
    view_apply(json_clone(view));
    json_free(r);
    app_redraw_all();
    app.hold_until = time_now_ms() + SESSION_HOLD_MS;
    if (pane_focused() && pane_focused()->term)
    {
        view_switch_note("here"); // (the session shown before this one: the next frame shows it)
    }
    autocmd_emit("session_changed");
    return 0;
}

static s32 session_switch(const char *id)
{
    return session_switch_from(id, true);
}

#define SESSION_GONE_MS 10000 // (how long the other sessions are tried: a server may name many and answer for none)

static void session_gone(void)
{
    if (app.stopping)
    { // (closed by server_stop, with every other: rextty ends too)
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 n = session_list(scratch.arena, &v);
    f64 until = time_now_ms() + SESSION_GONE_MS;
    for (s32 i = 1; i < n; i++)
    { // (the session shown before this one first: its terminals are here)
        if (app.kept_session_id[0] && !strcmp(v[i].id, app.kept_session_id))
        {
            SessionInfo kept = v[i];
            v[i] = v[0], v[0] = kept;
        }
    }
    for (s32 i = 0; i < n && time_now_ms() < until; i++)
    {
        if (!strcmp(v[i].id, app.session_id))
        {
            continue;
        }
        char old[128];
        copy_text(old, sizeof old, app.session_label);
        if (!session_switch_from(v[i].id, false))
        {
            notify(false, "session %s ended", old);
            scratch_end(scratch);
            return;
        }
    }
    scratch_end(scratch);
    if (n < 0 || time_now_ms() >= until)
    { // (couldn't ask: don't quit over a late answer; a lost connection ends us: app_start_reconnecting)
        app.session_ended = true;
        notify(true, n < 0 ? "can't list the sessions" : "the session ended, and no other could be shown in time");
        clear_error();
        return;
    }
    snprintf(app.exit_msg, sizeof app.exit_msg, "no sessions left");
    app.quit = true;
}

static void session_call(const char *method, const char *extra)
{
    if (!app.view_changes)
    {
        session_call_with(method, extra, NULL, NULL, 0);
    }
    else if (!session_call_with(method, extra, view_on_changed, &app.view_run, sizeof app.view_run))
    {
        app.view_change_count++;
    }
}

static void session_call_ids(const char *method, const char *key, const char *id, const char *other_key,
                             const char *other_id)
{
    Buffer b = {0};
    buffer_printf(&b, "\"%s\":", key);
    json_quote_str(&b, id);
    if (other_id)
    {
        json_kv(&b, other_key, other_id);
    }
    session_call(method, (char *)b.p);
    buffer_free(&b);
}

static s32 session_call_with(const char *method, const char *extra, RexReply reply, const void *context,
                             u64 context_size)
{
    if (!strncmp(method, "session.focus_", 14))
    {
        app.switch_at = time_now_ms(), app.switch_shown = false;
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
    s32 r = rex_call_with(&app.rex, method, (char *)b.p, reply, NULL, context, context_size);
    buffer_free(&b);
    return r;
}
