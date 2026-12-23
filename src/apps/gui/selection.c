// Selecting text in a pane with Ghostty's gestures, and the clipboard and primary selection.

// the selection of the pane the gesture is on, if it has one
static bool gui_selection_get(GhosttySelection *sel)
{
    return gui.sel_pane && gui.sel_pane->term &&
           ghostty_terminal_get(gui.sel_pane->term, GHOSTTY_TERMINAL_DATA_SELECTION, sel) == GHOSTTY_SUCCESS;
}

static void gui_selection_from_normal(GdkClipboard *cb)
{
    GhosttySelection sel;
    if (!gui_selection_get(&sel))
    {
        return;
    }
    u64 len = 0;
    ArenaTemp scratch = scratch_begin(NULL);
    char *text = normal_selection_text(scratch.arena, gui.sel_pane->term, &sel, &len);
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

static void gui_selection_set(Pane *pane, const GhosttySelection *sel)
{
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_SELECTION, sel);
    pane->dirty = true;
    gui_queue_render();
}

static void gui_selection_clear(void)
{
    GhosttySelection sel;
    if (!gui_selection_get(&sel))
    {
        return;
    }
    gui_selection_set(gui.sel_pane, NULL);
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
static void gui_pane_freed(Pane *pane)
{
    if (pane != gui.sel_pane)
    {
        return;
    }
    if (pane->term)
    {
        ghostty_selection_gesture_reset(gui.sel, pane->term);
    }
    gui.sel_pane = NULL;
    gui.selecting = false;
    gui_selection_stop_autoscroll();
}

// window point -> the pane's own pixels and cell (clamped into the pane)
static void gui_pane_point(Pane *pane, f64 x, f64 y, f64 *px, f64 *py, u16 *col, u16 *row)
{
    const Metrics *m = font_metrics();
    s32 pad_left, pad_top;
    gui_grid_padding(&pad_left, &pad_top);
    *px = x * gui.scale - (pad_left + pane->x * m->cell_w);
    *py = y * gui.scale - (pad_top + pane->y * m->cell_h);
    s32 c = (s32)floor(*px / m->cell_w), r = (s32)floor(*py / m->cell_h);
    c = CLAMP(c, 0, MAX(pane->w - 1, 0)), r = CLAMP(r, 0, MAX(pane->h - 1, 0));
    s32 view_x = c, view_y = r;
    viewport_from_window(pane, &view_x, &view_y);
    *col = (u16)view_x, *row = (u16)view_y;
    *px += (view_x - c) * m->cell_w;
    *py += *py < 0 ? 0 : (view_y - r) * m->cell_h; // (above the window: libghostty scrolls)
}

static bool gui_selection_ref_at(Pane *pane, u16 col, u16 row, GhosttyGridRef *ref)
{
    GhosttyPoint pt = {.tag = GHOSTTY_POINT_TAG_VIEWPORT, .value = {.coordinate = {.x = col, .y = row}}};
    *ref = (GhosttyGridRef){0};
    return ghostty_terminal_grid_ref(pane->term, pt, ref) == GHOSTTY_SUCCESS;
}

static void gui_selection_geometry(Pane *pane, GhosttySelectionGestureEvent ev)
{
    const Metrics *m = font_metrics();
    s32 first, last;
    viewport_visible(pane, &first, &last);
    GhosttySelectionGestureGeometry g = {.columns = (u32)MAX(pane->view_row_count ? pane->view_columns : pane->w, 1),
                                         .cell_width = (u32)m->cell_w,
                                         .padding_left = 0,
                                         .screen_height = (u32)MAX((last + 1) * m->cell_h, 1)};
    ghostty_selection_gesture_event_set(ev, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &g);
}

// the selection as the event leaves it; true while the pointer is past an edge, where the text scrolls under it
static bool gui_selection_extend(Pane *pane, GhosttySelectionGestureEvent event)
{
    GhosttySelection sel;
    if (ghostty_selection_gesture_event(gui.sel, pane->term, event, &sel) == GHOSTTY_SUCCESS)
    {
        gui_selection_set(pane, &sel);
    }
    GhosttySelectionGestureAutoscroll direction = GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_NONE;
    ghostty_selection_gesture_get(gui.sel, pane->term, GHOSTTY_SELECTION_GESTURE_DATA_AUTOSCROLL, &direction);
    return direction != GHOSTTY_SELECTION_GESTURE_AUTOSCROLL_NONE;
}

static gboolean gui_selection_on_autoscroll(gpointer user_data)
{
    Pane *pane = gui.sel_pane;
    if (!gui.selecting || !pane || !pane->term)
    {
        gui.autoscroll = 0;
        return G_SOURCE_REMOVE;
    }
    f64 px, py;
    u16 col, row;
    gui_pane_point(pane, gui.mouse_x, gui.mouse_y, &px, &py, &col, &row);
    GhosttyPointCoordinate vp = {.x = col, .y = row};
    GhosttySurfacePosition pos = {px, py};
    ghostty_selection_gesture_event_set(gui.sel_tick, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_VIEWPORT, &vp);
    ghostty_selection_gesture_event_set(gui.sel_tick, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos);
    gui_selection_geometry(pane, gui.sel_tick);
    if (!gui_selection_extend(pane, gui.sel_tick))
    {
        gui.autoscroll = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void gui_selection_press(Pane *pane, f64 x, f64 y, guint32 time_ms, GhosttyMods mods)
{
    if (!pane->term)
    {
        return;
    }
    if (gui.sel_pane != pane)
    { // (one selection at a time)
        gui_selection_clear();
        if (gui.sel_pane && gui.sel_pane->term)
        {
            ghostty_selection_gesture_reset(gui.sel, gui.sel_pane->term);
        }
        gui.sel_pane = pane;
    }
    f64 px, py;
    u16 col, row;
    GhosttyGridRef ref;
    gui_pane_point(pane, x, y, &px, &py, &col, &row);
    if (!gui_selection_ref_at(pane, col, row, &ref))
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
    if (ghostty_selection_gesture_event(gui.sel, pane->term, ev, &sel) == GHOSTTY_SUCCESS)
    {
        gui_selection_set(pane, &sel); // (a word, a line)
    }
    else
    {
        gui_selection_clear(); // (a single click starts over)
    }
}

static void gui_selection_drag(f64 x, f64 y, GhosttyMods mods)
{
    Pane *pane = gui.sel_pane;
    if (!pane || !pane->term)
    {
        return;
    }
    f64 px, py;
    u16 col, row;
    GhosttyGridRef ref;
    gui_pane_point(pane, x, y, &px, &py, &col, &row);
    if (!gui_selection_ref_at(pane, col, row, &ref))
    {
        return;
    }
    GhosttySurfacePosition pos = {px, py};
    bool rect = (mods & GHOSTTY_MODS_ALT) != 0; // (alt+drag: a block, as in Ghostty on Linux)
    ghostty_selection_gesture_event_set(gui.sel_drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
    ghostty_selection_gesture_event_set(gui.sel_drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos);
    ghostty_selection_gesture_event_set(gui.sel_drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_RECTANGLE, &rect);
    gui_selection_geometry(pane, gui.sel_drag);
    if (!gui_selection_extend(pane, gui.sel_drag))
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
    Pane *pane = gui.sel_pane;
    if (!pane || !pane->term)
    {
        return;
    }
    f64 px, py;
    u16 col, row;
    GhosttyGridRef ref;
    gui_pane_point(pane, x, y, &px, &py, &col, &row);
    bool ok = gui_selection_ref_at(pane, col, row, &ref);
    ghostty_selection_gesture_event_set(gui.sel_release, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, ok ? &ref : NULL);
    ghostty_selection_gesture_event(gui.sel, pane->term, gui.sel_release, NULL);
    // copy-on-select, to the primary selection (middle click pastes it), as Ghostty does
    gui_selection_from_normal(gtk_widget_get_primary_clipboard(gui.area));
}
