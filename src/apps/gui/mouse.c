// The mouse: tabs, borders, focus, the wheel, and programs that read it go through the core;
// the window selects text.

static void gui_mouse_cell(f64 x, f64 y, s32 *cx, s32 *cy)
{
    const Metrics *m = font_metrics();
    s32 pad_left, pad_top;
    gui_grid_padding(&pad_left, &pad_top);
    s32 c = (s32)floor((x * gui.scale - pad_left) / m->cell_w), r = (s32)floor((y * gui.scale - pad_top) / m->cell_h);
    *cx = CLAMP(c, 0, MAX(app.scr.cols - 1, 0));
    *cy = CLAMP(r, 0, MAX(app.scr.rows - 1, 0));
}

static s32 gui_mouse_mods(GhosttyMods m)
{ // as SGR mouse reports carry them
    return (m & GHOSTTY_MODS_SHIFT ? 4 : 0) | (m & GHOSTTY_MODS_ALT ? 8 : 0) | (m & GHOSTTY_MODS_CTRL ? 16 : 0);
}

static void gui_mouse_send(s32 button, f64 x, f64 y, bool release, bool no_forward)
{
    Mouse m = {.button = button, .release = release, .no_forward = no_forward};
    gui_mouse_cell(x, y, &m.x, &m.y);
    mouse_handle(&m);
}

// the link at a cell of the screen (in the pane there), or false
static bool gui_link_at(s32 cx, s32 cy, char *url, u64 size)
{
    Pane *pane = pane_at(cx, cy);
    return pane && pane->term &&
           pane_url_at(pane->term, GHOSTTY_POINT_TAG_VIEWPORT, cx - pane->x, cy - pane->y, url, size);
}

// the pointer's shape: a hand over a link while ctrl is held (ctrl+click opens it), a resize arrow over a border
static void gui_set_pointer(s32 cx, s32 cy, bool ctrl)
{
    const char *want = "text";
    char url[LINK_MAX_BYTES + 1];
    if (ctrl && gui_link_at(cx, cy, url, sizeof url))
    {
        want = "pointer";
    }
    else if (!pane_at(cx, cy))
    {
        want = "default";
        for (s32 i = 0; i < app.divider_count; i++)
        {
            const Divider *d = &app.divs[i];
            if (d->vertical ? cx == d->x && cy >= d->y && cy < d->y + d->len
                            : cy == d->y && cx >= d->x && cx < d->x + d->len)
            {
                want = d->vertical ? "col-resize" : "row-resize";
            }
        }
    }
    if (want != gui.pointer)
    {
        gui.pointer = want;
        gtk_widget_set_cursor_from_name(gui.area, want);
    }
}

static gboolean gui_on_scroll(GtkEventControllerScroll *c, f64 dx, f64 dy, gpointer user_data)
{
    if (!gui.started || app_modal())
    {
        return FALSE;
    }
    gui.scroll_acc += dy;
    s32 lines = (s32)gui.scroll_acc;
    if (!lines)
    {
        return TRUE;
    }
    gui.scroll_acc -= lines;
    s32 mods = gui_mouse_mods(gui_mods_of(gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(c))));
    for (s32 i = 0; i < MIN(abs(lines), 20); i++)
    {
        gui_mouse_send((lines < 0 ? 64 : 65) | mods, gui.mouse_x, gui.mouse_y, false, false);
    }
    gui_after_events();
    return TRUE;
}

static void gui_on_motion(GtkEventControllerMotion *c, f64 x, f64 y, gpointer user_data)
{
    gui.mouse_x = x, gui.mouse_y = y;
    if (!gui.started)
    {
        return;
    }
    GdkModifierType st = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(c));
    if (gui.selecting)
    {
        if (!(st & GDK_BUTTON1_MASK))
        {
            gui_selection_release(x, y); // (the release went elsewhere)
        }
        else
        {
            gui_selection_drag(x, y, gui_mods_of(st));
        }
        return;
    }
    s32 cx, cy;
    gui_mouse_cell(x, y, &cx, &cy);
    gui_set_pointer(cx, cy, (st & GDK_CONTROL_MASK) != 0);
    if (cx == gui.last_cx && cy == gui.last_cy)
    {
        return; // (reports are per cell)
    }
    gui.last_cx = cx, gui.last_cy = cy;
    s32 button = st & GDK_BUTTON1_MASK ? 0 : st & GDK_BUTTON2_MASK ? 1 : st & GDK_BUTTON3_MASK ? 2 : 3;
    gui_mouse_send(32 + button + gui_mouse_mods(gui_mods_of(st)), x, y, false, false);
    gui_after_events();
}

static void gui_on_click(GtkGestureClick *g, s32 n, f64 x, f64 y, gpointer user_data)
{
    gtk_widget_grab_focus(gui.area);
    if (!gui.started || app_modal())
    {
        return;
    }
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g));
    GhosttyMods mods = gui_mods_of(gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g)));
    s32 cx, cy;
    gui_mouse_cell(x, y, &cx, &cy);
    Pane *p = pane_at(cx, cy);
    char url[LINK_MAX_BYTES + 1];
    if (button == 1 && (mods & GHOSTTY_MODS_CTRL) && gui_link_at(cx, cy, url, sizeof url))
    { // ctrl+click opens a link (as in Ghostty)
        clear_error();
        if (link_open(url))
        {
            notify_failure(NULL);
        }
        gui_after_events();
        return;
    }
    // a program that reads the mouse gets it, unless shift is held (as in Ghostty)
    bool local = p && (!pane_wants_mouse(p) || (mods & GHOSTTY_MODS_SHIFT));
    if (button == 1 && local)
    {
        gui_mouse_send(0, x, y, false, true); // (focus the pane)
        GdkEvent *ev = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(g));
        gui_selection_press(p, x, y, ev ? gdk_event_get_time(ev) : 0, mods);
    }
    else if (button == 2 && local)
    {
        gui_mouse_send(1, x, y, false, true);
        gdk_clipboard_read_text_async(gtk_widget_get_primary_clipboard(gui.area), NULL, gui_on_paste_done, NULL);
    }
    else if (button >= 1 && button <= 3)
    {
        gui_mouse_send((s32)button - 1 + gui_mouse_mods(mods), x, y, false, false);
    }
    gui_after_events();
}

static void gui_on_release(GtkGestureClick *g, s32 n, f64 x, f64 y, gpointer user_data)
{
    if (!gui.started)
    {
        return;
    }
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g));
    GhosttyMods mods = gui_mods_of(gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g)));
    if (button == 1 && gui.selecting)
    {
        gui_selection_release(x, y);
        gui_mouse_send(0, x, y, true, true);
    }
    else if (button >= 1 && button <= 3)
    {
        gui_mouse_send((s32)button - 1 + gui_mouse_mods(mods), x, y, true, false);
    }
    gui_after_events();
}

static void gui_on_focus(GtkEventControllerFocus *c, gpointer in)
{
    gui.focused = in != NULL;
    if (gui.focused && gui.started)
    {
        app_claim(); // (the window in use sets the panes' sizes)
    }
    if (gui.focused)
    {
        gtk_im_context_focus_in(gui.im);
    }
    else
    {
        gtk_im_context_focus_out(gui.im);
        memset(gui.keys_down, 0, sizeof gui.keys_down); // (released in another window: the next press isn't a repeat)
    }
    Pane *p = gui.started ? pane_focused() : NULL;
    if (p && pane_mode_on(p->term, GHOSTTY_MODE_FOCUS_EVENT))
    {
        app_report((const u8 *)(gui.focused ? "\x1b[I" : "\x1b[O"), 3);
        gui_after_events();
    }
    gui_queue_render();
}

// Files dropped on a pane: it takes focus and their paths are typed into it, quoted for a shell and separated by
// spaces (as a terminal does), so a program such as Claude Code gets the files. The paths are valid on a Rex server
// on this machine; one on another machine needs Rex's upload, which rextty doesn't do yet.
static gboolean gui_on_drop(GtkDropTarget *target, const GValue *value, f64 x, f64 y, gpointer user_data)
{
    if (!gui.started || app_modal() || !G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST))
    {
        return FALSE;
    }
    if (servers_refuse_remote())
    {
        notify_failure("drop");
        return FALSE;
    }
    gui_mouse_send(0, x, y, false, true); // (focus the pane under the drop, as a click does)
    gui_mouse_send(0, x, y, true, true);
    Buffer b = {0};
    for (GSList *file = gdk_file_list_get_files(g_value_get_boxed(value)); file; file = file->next)
    {
        char *path = g_file_get_path(file->data);
        if (path)
        {
            if (b.len)
            {
                buffer_append_byte(&b, ' ');
            }
            gui_quote_path(&b, path);
            g_free(path);
        }
    }
    bool any = b.len > 0;
    if (any)
    {
        buffer_append_byte(&b, ' '); // (as Ghostty: the next word can follow)
        gui_paste_text((char *)b.p, b.len);
    }
    buffer_free(&b);
    gui_after_events();
    return any;
}
