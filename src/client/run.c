// The client's life: starting, reading from Rex and the panes, and the tick between frames.

static s32 app_start(const char *name)
{
    images_init();
    app.drag_div = -1;
    app.cursor_x = app.cursor_y = -1;
    if (!app.scr.cur)
    {
        app_resize(80, 24, 0, 0);
    }
    if (servers_connect(&app.rex, app_server, true))
    {
        return -1;
    }
    app.rex.on_event = event_on_rex;
    config_setup(); // (before attaching: options shape the layout)
    frontend_font_changed();
    if (theme_apply())
    {
        notify_failure(NULL);
    }
    app.mode = app.opt.start_mode;
    shell_bash_integration_file(); // (after init.lua: shell_integration comes from it)
    char label[160], sid[96] = "";
    if (app_restore && saved_open_session(app_restore, sid, sizeof sid))
    { // (open already: attach to it, not to a second copy)
        name = sid;
    }
    else if (app_restore)
    { // (after init.lua: the shell to start comes from it)
        if (saved_restore(app_restore, label, sizeof label, sid, sizeof sid))
        {
            return -1;
        }
        name = sid[0] ? sid : label; // (by id: another session could take the same name meanwhile)
    }
    if (app_attach(name, 0))
    {
        return -1;
    }
    config_emit("attached");
    rex_dispatch_queued(&app.rex);
    app.last_ping = time_now_ms();
    return 0;
}

static void app_rex_readable(void)
{
    if (app.reconnecting)
    {
        return;
    }
    if (rex_on_readable(&app.rex) < 0)
    {
        if (app.stopping)
        {
            snprintf(app.exit_msg, sizeof app.exit_msg, "stopped the Rex server");
            app.quit = true;
            return;
        }
        app_start_reconnecting();
    }
}

static void app_pane_readable(Pane *p)
{
    if (pane_on_readable(p) < 0 && !p->exited)
    {
        bool was_live = p->term && p->fails == 0;
        if (!was_live)
        {
            p->fails = MIN(p->fails + 1, 5);
        }
        p->retry_at = time_now_ms() + (was_live ? 1000 : 1000 << p->fails); // (up to 32 s if it keeps failing)
    }
}

static Pane *app_pane_by_gen(u64 gen)
{
    return pane_by_gen(gen);
}

// the work between events; returns how long until it's due again (ms)
static s32 app_tick(void)
{
    f64 edit_due = 0; // (keys waiting for a change to be drawn: when they go on regardless)
    if (app.reconnecting && time_now_ms() >= app.reconnect_at)
    {
        app_try_reconnect();
    }
    if (!app.reconnecting)
    {
        rex_drain(&app.rex);
        rex_dispatch_queued(&app.rex);
        navigation_run_deferred();
        jump_tick();
        edit_due = normal_edit_tick();
    }
    mode_trip_check(); // (a trip's command finished outside a key: a minibuffer closed by a callback)
    key_flush_forward();
    config_emit_queued();
    if (app.reload_pending && !config_busy())
    {
        app.reload_pending = false;
        if (command_run("reload"))
        {
            notify_failure(NULL);
        }
    }
    f64 now = time_now_ms(), wake = now + PING_MS;
    if (edit_due)
    {
        wake = MIN(wake, edit_due);
    }
    for (s32 i = 0; i < app.pane_count; i++)
    { // reopen streams that dropped, and send sizes that waited for bash's redraw (pane_send_resize)
        Pane *p = app.panes[i];
        if (p->asked_w && now >= p->resize_redraw_until)
        {
            pane_send_resize(p); // (nothing if its size is the one asked)
        }
        else if (p->asked_w)
        {
            wake = MIN(wake, p->resize_redraw_until);
        }
        if (now < p->resized_at + PANE_RESIZE_REST_MS)
        {
            wake = MIN(wake, p->resized_at + PANE_RESIZE_REST_MS); // (its border rests: its own width)
        }
        if (p->state == PANE_CLOSED && !p->exited && !p->ticket_pending && p->retry_at)
        {
            if (now >= p->retry_at)
            {
                p->retry_at = 0;
                pane_request_ticket(p);
            }
            else
            {
                wake = MIN(wake, p->retry_at);
            }
        }
    }
    if (app.message[0])
    {
        if (now >= app.message_until)
        {
            app.message[0] = 0, app.bar_dirty = true; // (once: gone)
        }
        else
        {
            wake = MIN(wake, app.message_until);
        }
    }
    if (app.sizes_until)
    {
        if (now >= app.sizes_until)
        {
            app.sizes_until = 0, app.layout_dirty = true; // (once: gone)
        }
        else
        {
            wake = MIN(wake, app.sizes_until);
        }
    }
    if (app.reconnecting)
    {
        wake = MIN(wake, app.reconnect_at);
    }
    clue_tick(now, &wake);
    normal_tick(now, &wake);
    activity_tick(now, &wake);
    f64 async_at = async_tick(now); // (Lua's timers and programs)
    if (async_at)
    {
        wake = MIN(wake, async_at);
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        f64 at = pane_compress(app.panes[i], now);
        if (at)
        {
            wake = MIN(wake, at);
        }
    }
    if (!app.reconnecting && now - app.last_ping > PING_MS)
    {
        websocket_send(&app.rex.ws, WS_PING, "", 0);
        app.last_ping = now;
    }
    return (s32)MAX(wake - time_now_ms(), 0) + 1;
}

static inline bool app_needs_compose(void)
{
    if (app.layout_dirty || app.bar_dirty || app.scr.repaint || app_title_dirty || (app.pick.on && app.pick.dirty))
    {
        return true;
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (app.panes[i]->dirty && !app.panes[i]->in_other_tab)
        {
            return true; // (another tab's output draws nothing)
        }
    }
    return false;
}
