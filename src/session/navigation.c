// Going back: undoing a close (with its programs still running), and going back and forward
// through the panes you visited, across sessions. Also the work the main loop does later
// (switching sessions makes synchronous calls) and the view's lookups the session files share.

static const Json *view_tab_json(const char *window_id)
{
    const Json *tabs = json_get(app.view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        if (!strcmp(json_get_str(w, "window_id", ""), window_id))
        {
            return w;
        }
    }
    return NULL;
}

// the layer of the active tab that holds a block (NULL if none)
static const Json *view_layer_of(const char *block_id)
{
    const Json *w = view_tab_json(view_active_tab_id());
    const Json *layers = json_get(w, "layers");
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        const Json *blocks = json_get(l, "blocks");
        for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
        {
            if (!strcmp(json_get_str(b, "block_id", ""), block_id))
            {
                return l;
            }
        }
    }
    return NULL;
}

static const Json *view_tiled_layer(void)
{
    const Json *w = view_tab_json(view_active_tab_id());
    const Json *layers = json_get(w, "layers");
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        if (!strcmp(json_get_str(l, "kind", ""), "tiled"))
        {
            return l;
        }
    }
    return NULL;
}

// ---------------------------------------------------------------------------
// work for the main loop: switching sessions makes synchronous calls, which
// must not run inside another reply's callback

static void navigation_defer_switch(const char *session_id, const char *block_id)
{
    copy_text(app.defer_session, sizeof app.defer_session, session_id);
    copy_text(app.defer_block, sizeof app.defer_block, block_id);
}

// how long a Neovim given alt+h/j/k/l may take to hand the focus back
#define NAVIGATE_ANSWER_MS 1000

static void navigation_may_hand_back(const Pane *p)
{
    app.navigate_gen = p ? p->gen : 0;
    app.navigate_until = time_now_ms() + NAVIGATE_ANSWER_MS;
}

static void navigation_hand_back(const Pane *p, s32 direction)
{
    // only an answer to a key just given to it, and once: what a program prints can't move the focus
    if (p->gen == app.navigate_gen && time_now_ms() < app.navigate_until)
    {
        app.navigate_until = 0;
        app.hand_back = direction + 1;
    }
}

static void navigation_run_deferred(void)
{
    if (app.hand_back)
    {
        static const char *const moves[] = {"panefocus left", "panefocus down", "panefocus up", "panefocus right"};
        const char *command = moves[app.hand_back - 1];
        app.hand_back = 0;
        Pane *focused = pane_focused();
        if (focused && focused->gen == app.navigate_gen && command_run(command)) // (not if the focus left it since)
        {
            notify_failure(NULL);
        }
    }
    if (!app.defer_session[0])
    {
        return;
    }
    char sid[96], bid[96];
    copy_text(sid, sizeof sid, app.defer_session);
    copy_text(bid, sizeof bid, app.defer_block);
    app.defer_session[0] = app.defer_block[0] = 0;
    if (strcmp(sid, app.session_id) != 0 && session_switch(sid))
    {
        notify_failure(NULL);
        return;
    }
    if (bid[0])
    {
        pane_focus_block(bid);
    }
}

// ---------------------------------------------------------------------------
// undo close

static void navigation_on_undo(void *context, const Json *payload, const Json *error)
{
    if (error)
    {
        notify(false, "%s",
               !strcmp(json_get_str(error, "code", ""), "not_found") ? "nothing to undo"
                                                                     : json_get_str(error, "message", "?"));
        return;
    }
    const char *sid = json_get_str(payload, "session_id", "");
    if (*sid && strcmp(sid, app.session_id) != 0)
    {
        navigation_defer_switch(sid, json_get_str(payload, "block_id", ""));
    }
}

static s32 command_undo(Args *a)
{
    rex_call(&app.rex, "client.undo_close", "{}", navigation_on_undo, NULL);
    return 0;
}

// ---------------------------------------------------------------------------
// focus history: Rex remembers where focus went, in every session

static void navigation_history_reset(void)
{
    if (app.hist_moving)
    {
        return;
    }
    app.has_history_cursor = false;
    app.history_forward_count = 0;
}

static void navigation_on_back(void *context, const Json *payload, const Json *error)
{
    app.hist_moving = false;
    if (error || !json_get_bool(payload, "reversed", false))
    {
        if (app.history_forward_count)
        {
            app.history_forward_count--; // (we didn't leave it)
        }
        notify(false, "%s", error ? json_get_str(error, "message", "?") : "no further back");
        return;
    }
    app.has_history_cursor = json_get(payload, "cursor") != NULL;
    app.history_cursor = json_get_int(payload, "cursor", 0, 0, INT64_MAX);
    const char *sid = json_get_str(payload, "session_id", "");
    if (*sid && strcmp(sid, app.session_id) != 0)
    {
        navigation_defer_switch(sid, json_get_str(payload, "block_id", ""));
    }
}

static s32 command_historyback(Args *a)
{
    if (app.history_forward_count == (s32)array_count(app.hist_fwd))
    {
        memmove(app.hist_fwd, app.hist_fwd + 1, sizeof app.hist_fwd[0] * (array_count(app.hist_fwd) - 1));
        app.history_forward_count--;
    }
    HistoryPlace *pl = &app.hist_fwd[app.history_forward_count++];
    copy_text(pl->session_id, sizeof pl->session_id, app.session_id);
    copy_text(pl->block_id, sizeof pl->block_id, app.focused);
    Buffer b = {0};
    buffer_append_text(&b, "{");
    if (app.has_history_cursor)
    {
        buffer_printf(&b, "\"cursor\":%" PRId64, app.history_cursor);
    }
    buffer_append_byte(&b, '}');
    app.hist_moving = true;
    s32 r = rex_call(&app.rex, "focus_history.reverse", (char *)b.p, navigation_on_back, NULL);
    if (r)
    { // (no reply will come: the place just kept for historyforward goes again)
        app.hist_moving = false;
        app.history_forward_count--;
    }
    buffer_free(&b);
    return r;
}

static s32 command_historyforward(Args *a)
{
    if (!app.history_forward_count)
    {
        notify(false, "no further forward");
        return 0;
    }
    HistoryPlace pl = app.hist_fwd[--app.history_forward_count];
    if (strcmp(pl.session_id, app.session_id) != 0)
    {
        navigation_defer_switch(pl.session_id, pl.block_id);
    }
    else
    {
        pane_focus_block(pl.block_id);
    }
    return 0;
}
