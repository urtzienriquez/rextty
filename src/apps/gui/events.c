// The GUI's event source: the Rex connection and every pane's stream, in GLib's main loop.

static void gui_source_sync_fds(GSource *s)
{
    s32 want[1 + 512 + 64], nwant = 0;
    if (!app.reconnecting && app.rex.ws.fd >= 0)
    {
        want[nwant++] = app.rex.ws.fd;
    }
    for (s32 i = 0; i < pane_count_streams() && nwant < 1 + 512; i++)
    {
        Pane *pane = pane_stream_at(i);
        if (pane->ws.fd >= 0 && pane->state != PANE_CLOSED)
        {
            want[nwant++] = pane->ws.fd;
        }
    }
    nwant += async_fds(want + nwant, (s32)array_count(want) - nwant); // (Lua's programs' pipes)
    for (s32 i = 0; i < gui.watch_count;)
    { // (gone)
        bool keep = false;
        for (s32 j = 0; j < nwant && !keep; j++)
        {
            keep = want[j] == gui.watches[i].fd;
        }
        if (keep)
        {
            i++;
            continue;
        }
        g_source_remove_unix_fd(s, gui.watches[i].tag);
        gui.watches[i] = gui.watches[--gui.watch_count];
    }
    for (s32 j = 0; j < nwant; j++)
    { // (new)
        bool have = false;
        for (s32 i = 0; i < gui.watch_count && !have; i++)
        {
            have = gui.watches[i].fd == want[j];
        }
        if (have)
        {
            continue;
        }
        *arena_array_push(gui.arena, gui.watches, gui.watch_count, gui.watch_capacity) =
            (GuiWatch){g_source_add_unix_fd(s, want[j], G_IO_IN | G_IO_HUP | G_IO_ERR), want[j]};
    }
}

static gboolean gui_source_prepare(GSource *s, gint *timeout)
{
    gui_source_sync_fds(s);
    gint64 now = g_get_monotonic_time();
    if (now >= gui.deadline)
    {
        *timeout = 0;
        return TRUE;
    }
    *timeout = (gint)MIN((gui.deadline - now + 999) / 1000, G_MAXINT);
    return FALSE;
}

static gboolean gui_source_check(GSource *s)
{
    if (g_get_monotonic_time() >= gui.deadline)
    {
        return TRUE;
    }
    for (s32 i = 0; i < gui.watch_count; i++)
    {
        if (g_source_query_unix_fd(s, gui.watches[i].tag))
        {
            return TRUE;
        }
    }
    return FALSE;
}

static gboolean gui_source_dispatch(GSource *s, GSourceFunc cb, gpointer user_data)
{
    s32 ready[64], n = 0;
    for (s32 i = 0; i < gui.watch_count && n < (s32)array_count(ready); i++)
    {
        if (g_source_query_unix_fd(s, gui.watches[i].tag))
        {
            ready[n++] = gui.watches[i].fd;
        }
    }
    for (s32 k = 0; k < n; k++)
    { // (the handlers may close streams: look each one up again)
        s32 fd = ready[k];
        if (fd == app.rex.ws.fd && !app.reconnecting)
        {
            app_rex_readable();
            continue;
        }
        bool pane = false;
        for (s32 i = 0; i < pane_count_streams() && !pane; i++)
        {
            if (pane_stream_at(i)->ws.fd == fd)
            {
                app_pane_readable(pane_stream_at(i));
                pane = true;
            }
        }
        if (!pane)
        {
            async_readable(fd); // (a pipe of a program Lua started; nothing if it's none of them)
        }
    }
    gui_after_events();
    return G_SOURCE_CONTINUE;
}

static GSourceFuncs gui_source_funcs = {gui_source_prepare, gui_source_check, gui_source_dispatch, NULL, NULL, NULL};
