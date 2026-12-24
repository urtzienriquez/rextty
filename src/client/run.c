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
    app.pane_sizes_at = time_now_ms() + WINDOW_SETTLE_MS;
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
    autocmd_emit("attached");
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

static void app_pane_readable(Pane *pane)
{
    if (pane_on_readable(pane) < 0 && !pane->exited)
    {
        // (a terminal is there from the snapshot's READY on: a stream that ends before all of it came was not live)
        bool cut_short = pane_history_pending(pane) && !pane->snapshot_finished;
        bool was_live = pane->term && pane->fails == 0 && !cut_short;
        if (!was_live)
        {
            pane_history_drop(pane);
            pane->fails = MIN(pane->fails + 1, 5);
        }
        pane->retry_at = time_now_ms() + (was_live ? 1000 : 1000 << pane->fails); // (up to 32 s if it keeps failing)
    }
}

static Pane *app_pane_by_gen(u64 gen)
{
    for (s32 i = 0; i < pane_count_streams(); i++)
    {
        if (pane_stream_at(i)->gen == gen)
        {
            return pane_stream_at(i);
        }
    }
    return NULL;
}

// a tick this long can delay a frame: it is logged with what took the time
#define SLOW_TICK_MS 4.0

// how long a tick restores panes' histories (all panes together; a page at least for each)
#define HISTORY_TICK_MS 2.0
// how long a tick compresses the history of quiet panes (all together), and the longest that frames put it off
#define COMPRESS_TICK_MS 2.0
#define ZIP_LATEST_MS 250.0

// the work between events; returns how long until it's due again (ms)
static s32 app_tick(void)
{
    f64 began = time_now_ms();
    f64 edit_due = 0;    // (keys waiting for a change to be drawn: when they go on regardless)
    f64 search_due = 0;  // (a search of a long history goes on)
    f64 jump_due = 0;    // (a jump waiting for its pane's text)
    key_flush_forward(); // (what was typed goes to the pane it was typed in, before a message can move the focus)
    if (app.reconnecting && time_now_ms() >= app.reconnect_at)
    {
        app_try_reconnect();
    }
    f64 switch_wake = began + PING_MS;
    servers_tick(began, &switch_wake);
    if (!app.reconnecting)
    {
        rex_drain(&app.rex);
        navigation_run_deferred();
        jump_due = jump_tick();
        edit_due = normal_edit_tick();
        search_due = normal_search_tick();
    }
    picker_refresh_tick();
    mode_trip_check(); // (a trip's command finished outside a key: a minibuffer closed by a callback)
    key_flush_forward();
    autocmd_emit_queued();
    if (app.reload_pending && !config_busy())
    {
        app.reload_pending = false;
        if (command_run("reload"))
        {
            notify_failure(NULL);
        }
    }
    f64 now = time_now_ms(), wake = MIN(now + PING_MS, switch_wake);
    f64 rex_ms = now - began; // (Rex's messages, Lua's events)
    if (edit_due)
    {
        wake = MIN(wake, edit_due);
    }
    if (search_due)
    {
        wake = MIN(wake, search_due);
    }
    if (jump_due)
    {
        wake = MIN(wake, jump_due);
    }
    if (app.pane_sizes_at && now >= app.pane_sizes_at)
    { // (the window has the size it keeps)
        app.pane_sizes_at = 0;
        for (s32 i = 0; i < app.pane_count; i++)
        {
            pane_send_resize(app.panes[i]);
        }
    }
    else if (app.pane_sizes_at)
    {
        wake = MIN(wake, app.pane_sizes_at);
    }
    for (s32 i = 0; i < app.pane_count; i++)
    { // reopen streams that dropped, and send sizes that waited for bash's redraw (pane_send_resize)
        Pane *pane = app.panes[i];
        if (pane->asked_w && now >= pane->resize_redraw_until)
        {
            pane_send_resize(pane); // (nothing if its size is the one asked)
        }
        else if (pane->asked_w)
        {
            wake = MIN(wake, pane->resize_redraw_until);
        }
        if (now < pane->resized_at + PANE_RESIZE_REST_MS)
        {
            wake = MIN(wake, pane->resized_at + PANE_RESIZE_REST_MS); // (its border rests: its own width)
        }
        if (pane->state == PANE_CLOSED && !pane->exited && !pane->ticket_pending && pane->retry_at)
        {
            if (now >= pane->retry_at)
            {
                pane->retry_at = 0;
                pane_request_ticket(pane);
            }
            else
            {
                wake = MIN(wake, pane->retry_at);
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
    key_tick(now, &wake);
    clue_tick(now, &wake);
    normal_tick(now, &wake);
    activity_tick(now, &wake);
    watch_tick(now, &wake);
    f64 async_at = async_tick(now); // (Lua's timers and programs)
    if (async_at)
    {
        wake = MIN(wake, async_at);
    }
    if (app.rex.queued_count)
    {
        wake = now; // (what came during a handler's own call: after a look at input, and a frame)
    }
    if (!app.reconnecting)
    {
        pane_open_next();
    }
    if (app.hold_until > now)
    { // (past: a frame is due, and the window may be out of sight, drawing none)
        wake = MIN(wake, app.hold_until);
    }
    f64 compress_began = time_now_ms();
    f64 restore_stop = compress_began + HISTORY_TICK_MS;
    // (a frame goes before compressing, which can wait; but not forever, where one pane never rests)
    bool frame_waits = app_needs_compose() && now < app.compressed_at + ZIP_LATEST_MS, compressing = false;
    f64 compress_stop = frame_waits ? 0 : compress_began + COMPRESS_TICK_MS;
    app.compressed_at = frame_waits ? app.compressed_at : now;
    for (s32 i = 0; i < pane_count_streams(); i++)
    {
        Pane *pane = pane_stream_at(i);
        if (pane->waiting.len)
        { // (output that came in the last turn; its stream may say nothing more)
            app_pane_readable(pane);
            wake = pane->waiting.len ? now : wake;
        }
        if (pane_history_restore(pane, restore_stop))
        {
            wake = now; // (the rest after a look at input, and a frame)
        }
        f64 at = pane_compress(pane, now, compress_stop, &app.trim_due);
        if (at)
        {
            wake = MIN(wake, at);
            compressing |= at < compress_began + ZIP_IDLE_MS / 2;
        }
    }
    if (app.trim_due && !compressing && !frame_waits)
    { // (once, after the last pane: what a flood used goes back to the system)
        app.trim_due = false;
        malloc_trim(0);
    }
    f64 ended = time_now_ms();
    if (ended - began > SLOW_TICK_MS)
    {
        LOG("tick: %.1f ms (Rex and Lua %.1f, timers %.1f, compressing %.1f)", ended - began, rex_ms,
            compress_began - now, ended - compress_began);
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
    if (app.layout_dirty || app.borders_dirty || app.bar_dirty || app.scr.repaint || app_title_dirty ||
        (app.pick.on && app.pick.dirty))
    {
        return true;
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (app.panes[i]->dirty && !app.panes[i]->in_other_tab && app.panes[i]->w > 0)
        {
            return true; // (the output of a pane out of sight draws nothing: another tab's, or behind a zoom)
        }
    }
    return false;
}
