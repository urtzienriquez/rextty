// Selecting text in a pane with Ghostty's gestures, and the clipboard and primary selection.

static void gui_selection_from_normal(GdkClipboard *cb)
{
    Pane *p = gui.sel_pane;
    if (!p || !p->term)
    {
        return;
    }
    GhosttySelection sel;
    if (ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_SELECTION, &sel) != GHOSTTY_SUCCESS)
    {
        return;
    }
    u64 len = 0;
    ArenaTemp scratch = scratch_begin(NULL);
    char *text = normal_selection_text(scratch.arena, p->term, &sel, &len);
    if (text)
    {
        gdk_clipboard_set_text(cb, text);
    }
    scratch_end(scratch);
}

// NORMAL mode yanked: the clipboard, and the primary selection too (middle click)
static void gui_set_clipboard(const char *text, u64 n)
{
    if (!gui.area)
    {
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL); // (its n bytes: text may go on past them, as a program's copy does)
    char *copy = arena_push(scratch.arena, n + 1);
    memcpy(copy, text, n);
    copy[n] = 0;
    gdk_clipboard_set_text(gtk_widget_get_clipboard(gui.area), copy);
    gdk_clipboard_set_text(gtk_widget_get_primary_clipboard(gui.area), copy);
    scratch_end(scratch);
}

static void gui_selection_clear(void)
{
    Pane *p = gui.sel_pane;
    if (!p || !p->term)
    {
        return;
    }
    GhosttySelection sel;
    if (ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_SELECTION, &sel) != GHOSTTY_SUCCESS)
    {
        return;
    }
    ghostty_terminal_set(p->term, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
    p->dirty = true;
}

static void gui_selection_set(Pane *p, const GhosttySelection *sel)
{
    ghostty_terminal_set(p->term, GHOSTTY_TERMINAL_OPT_SELECTION, sel);
    p->dirty = true;
    gui_queue_render();
}

static void gui_selection_stop_autoscroll(void)
{
    if (gui.autoscroll)
    {
        g_source_remove(gui.autoscroll);
    }
    gui.autoscroll = 0;
}

// the pane let go of: forget the gesture's hold on it
static void gui_pane_freed(Pane *p)
{
    if (p != gui.sel_pane)
    {
        return;
    }
    if (p->term)
    {
        ghostty_selection_gesture_reset(gui.sel, p->term);
    }
    gui.sel_pane = NULL;
    gui.selecting = false;
    gui_selection_stop_autoscroll();
}

// window point -> the pane's own pixels and cell (clamped into the pane)
static void gui_pane_point(Pane *p, f64 x, f64 y, f64 *px, f64 *py, u16 *col, u16 *row)
{
    const Metrics *m = font_metrics();
    s32 pad_left, pad_top;
    gui_grid_padding(&pad_left, &pad_top);
    *px = x * gui.scale - (pad_left + p->x * m->cell_w);
    *py = y * gui.scale - (pad_top + p->y * m->cell_h);
    s32 c = (s32)floor(*px / m->cell_w), r = (s32)floor(*py / m->cell_h);
    c = CLAMP(c, 0, MAX(p->w - 1, 0)), r = CLAMP(r, 0, MAX(p->h - 1, 0));
    s32 view_x = c, view_y = r;
    viewport_from_window(p, &view_x, &view_y);
    *col = (u16)view_x, *row = (u16)view_y;
    *px += (view_x - c) * m->cell_w;
    *py += *py < 0 ? 0 : (view_y - r) * m->cell_h; // (above the window: libghostty scrolls)
}

static bool gui_selection_ref_at(Pane *p, u16 col, u16 row, GhosttyGridRef *ref)
{
    GhosttyPoint pt = {.tag = GHOSTTY_POINT_TAG_VIEWPORT, .value = {.coordinate = {.x = col, .y = row}}};
    *ref = (GhosttyGridRef){0};
    return ghostty_terminal_grid_ref(p->term, pt, ref) == GHOSTTY_SUCCESS;
}

static void gui_selection_geometry(Pane *p, GhosttySelectionGestureEvent ev)
{
    const Metrics *m = font_metrics();
    s32 first, last;
    viewport_visible(p, &first, &last);
    GhosttySelectionGestureGeometry g = {.columns = (u32)MAX(p->view_row_count ? p->view_columns : p->w, 1),
                                         .cell_width = (u32)m->cell_w,
                                         .padding_left = 0,
                                         .screen_height = (u32)MAX((last + 1) * m->cell_h, 1)};
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &g);
}

static gboolean gui_selection_on_autoscroll(gpointer user_data)
{
    Pane *p = gui.sel_pane;
    if (!gui.selecting || !p || !p->term)
    {
        gui.autoscroll = 0;
        return G_SOURCE_REMOVE;
    }
    f64 px, py;
    u16 col, row;
    gui_pane_point(p, gui.mouse_x, gui.mouse_y, &px, &py, &col, &row);
    GhosttyPointCoordinate vp = {.x = col, .y = row};
    GhosttySurfacePosition pos = {px, py};
    ghostty_selection_gesture_event_set(gui.sel_tick, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_VIEWPORT, &vp);
    ghostty_selection_gesture_event_set(gui.sel_tick, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos);
    gui_selection_geometry(p, gui.sel_tick);
    GhosttySelection sel;
    if (ghostty_selection_gesture_event(gui.sel, p->term, gui.sel_tick, &sel) == GHOSTTY_SUCCESS)
    {
        gui_selection_set(p, &sel);
    }
    GhosttySelectionGestureAutoscroll dir = GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_NONE;
    ghostty_selection_gesture_get(gui.sel, p->term, GHOSTTY_SELECTION_GESTURE_DATA_AUTOSCROLL, &dir);
    if (dir == GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_NONE)
    {
        gui.autoscroll = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void gui_selection_press(Pane *p, f64 x, f64 y, guint32 time_ms, GhosttyMods mods)
{
    if (!p->term)
    {
        return;
    }
    if (gui.sel_pane != p)
    { // (one selection at a time)
        gui_selection_clear();
        if (gui.sel_pane && gui.sel_pane->term)
        {
            ghostty_selection_gesture_reset(gui.sel, gui.sel_pane->term);
        }
        gui.sel_pane = p;
    }
    f64 px, py;
    u16 col, row;
    GhosttyGridRef ref;
    gui_pane_point(p, x, y, &px, &py, &col, &row);
    if (!gui_selection_ref_at(p, col, row, &ref))
    {
        return;
    }
    GhosttySurfacePosition pos = {px, py};
    u64 t = (u64)time_ms * 1000000u, interval = 500u * 1000000u; // (Ghostty's click-repeat-interval)
    f64 distance = font_metrics()->cell_w;
    GhosttySelectionGestureBehaviors b = {GHOSTTY_SELECTION_GESTURE_BEHAVIOR_CELL,
                                          GHOSTTY_SELECTION_GESTURE_BEHAVIOR_WORD,
                                          (mods & GHOSTTY_MODS_CTRL) ? GHOSTTY_SELECTION_GESTURE_BEHAVIOR_OUTPUT
                                                                     : GHOSTTY_SELECTION_GESTURE_BEHAVIOR_LINE};
    GhosttySelectionGestureEvent ev = gui.sel_press;
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos);
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &t);
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS, &interval);
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE, &distance);
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_BEHAVIORS, &b);
    GhosttySelection sel;
    gui.selecting = true;
    if (ghostty_selection_gesture_event(gui.sel, p->term, ev, &sel) == GHOSTTY_SUCCESS)
    {
        gui_selection_set(p, &sel); // (a word, a line)
    }
    else
    {
        gui_selection_clear(); // (a single click starts over)
    }
}

static void gui_selection_drag(f64 x, f64 y, GhosttyMods mods)
{
    Pane *p = gui.sel_pane;
    if (!p || !p->term)
    {
        return;
    }
    f64 px, py;
    u16 col, row;
    GhosttyGridRef ref;
    gui_pane_point(p, x, y, &px, &py, &col, &row);
    if (!gui_selection_ref_at(p, col, row, &ref))
    {
        return;
    }
    GhosttySurfacePosition pos = {px, py};
    bool rect = (mods & GHOSTTY_MODS_ALT) != 0; // (alt+drag: a block, as in Ghostty on Linux)
    ghostty_selection_gesture_event_set(gui.sel_drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
    ghostty_selection_gesture_event_set(gui.sel_drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos);
    ghostty_selection_gesture_event_set(gui.sel_drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_RECTANGLE, &rect);
    gui_selection_geometry(p, gui.sel_drag);
    GhosttySelection sel;
    if (ghostty_selection_gesture_event(gui.sel, p->term, gui.sel_drag, &sel) == GHOSTTY_SUCCESS)
    {
        gui_selection_set(p, &sel);
    }
    GhosttySelectionGestureAutoscroll dir = GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_NONE;
    ghostty_selection_gesture_get(gui.sel, p->term, GHOSTTY_SELECTION_GESTURE_DATA_AUTOSCROLL, &dir);
    if (dir == GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_NONE)
    {
        gui_selection_stop_autoscroll();
    }
    else if (!gui.autoscroll)
    {
        gui.autoscroll = g_timeout_add(15, gui_selection_on_autoscroll, NULL);
    }
}

static void gui_selection_release(f64 x, f64 y)
{
    gui.selecting = false;
    gui_selection_stop_autoscroll();
    Pane *p = gui.sel_pane;
    if (!p || !p->term)
    {
        return;
    }
    f64 px, py;
    u16 col, row;
    GhosttyGridRef ref;
    gui_pane_point(p, x, y, &px, &py, &col, &row);
    bool ok = gui_selection_ref_at(p, col, row, &ref);
    ghostty_selection_gesture_event_set(gui.sel_release, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, ok ? &ref : NULL);
    ghostty_selection_gesture_event(gui.sel, p->term, gui.sel_release, NULL);
    // copy-on-select, to the primary selection (middle click pastes it), as Ghostty does
    gui_selection_from_normal(gtk_widget_get_primary_clipboard(gui.area));
}
