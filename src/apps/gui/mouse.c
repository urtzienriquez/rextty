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
    if (!pane || !pane->term)
    {
        return false;
    }
    s32 x = cx - pane->x, y = cy - pane->y;
    viewport_from_window(pane, &x, &y);
    return pane_url_at(pane->term, GHOSTTY_POINT_TAG_VIEWPORT, x, y, url, size);
}

// ---------------------------------------------------------------------------
// Dragging a pane's scrollbar

// is the pointer (x, y: the window's points) on pane p's scrollbar?
static bool gui_scrollbar_at(Pane *pane, f64 x, f64 y)
{
    s32 pad_left, pad_top;
    gui_grid_padding(&pad_left, &pad_top);
    f64 px = x * gui.scale - pad_left, py = y * gui.scale - pad_top;
    if (py >= picker_top() * font_metrics()->cell_h)
    {
        return false; // (the minibuffer covers it)
    }
    GuiScrollbar bar;
    return gui_scrollbar_of(pane, &bar) && px >= bar.x - 4 && px <= bar.x + bar.w + 1; // (a little wider: it's thin)
}

// the view where the pointer (y: the window's points) puts the scrollbar's middle
static void gui_scrollbar_drag_to(Pane *pane, f64 y)
{
    s32 pad_left, pad_top;
    gui_grid_padding(&pad_left, &pad_top);
    GuiScrollbar bar;
    if (!gui_scrollbar_of(pane, &bar) || bar.track_h <= bar.thumb_h)
    {
        return;
    }
    f64 py = y * gui.scale - pad_top, room = (f64)(bar.rows.total - bar.rows.len);
    f64 part = (py - bar.track_y - bar.thumb_h / 2.0) / (bar.track_h - bar.thumb_h);
    s64 target = (s64)(CLAMP(part, 0, 1) * room + 0.5);
    s32 lines = (s32)(target - (s64)bar.rows.offset);
    if (!lines)
    {
        return;
    }
    if (normal_on_pane(pane))
    {
        normal_wheel(lines);
    }
    else
    {
        pane_scroll(pane, lines);
    }
}

// clang-format off
// GTK's (CSS's) name of each pointer a program may ask for (OSC 22), indexed by GhosttyMouseShape
static const char *const gui_pointer_names[] = {
    "default", "context-menu", "help", "pointer", "progress", "wait", "cell", "crosshair", "text", "vertical-text",
    "alias", "copy", "move", "no-drop", "not-allowed", "grab", "grabbing", "all-scroll", "col-resize", "row-resize",
    "n-resize", "e-resize", "s-resize", "w-resize", "ne-resize", "nw-resize", "se-resize", "sw-resize", "ew-resize",
    "ns-resize", "nesw-resize", "nwse-resize", "zoom-in", "zoom-out",
};
// clang-format on

// the pointer's shape at x, y (the window's points; cx, cy its cell): a hand over a link while ctrl is held (ctrl+click
// opens it), a hand that grabs over a scrollbar, a resize arrow over a border, else the one the pane's program asked
// for (OSC 22)
static void gui_set_pointer(f64 x, f64 y, s32 cx, s32 cy, bool ctrl)
{
    const char *want = "text";
    bool covered = cy >= picker_top(); // (the minibuffer: nothing under it shows through, links and borders neither)
    if (covered)
    {
        cx = cy = -1;
    }
    Pane *pane = pane_at(cx, cy);
    GhosttyMouseShape shape = GHOSTTY_MOUSE_SHAPE_TEXT;
    if (pane && pane->term &&
        ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_MOUSE_SHAPE, &shape) == GHOSTTY_SUCCESS &&
        (u32)shape < array_count(gui_pointer_names))
    {
        want = gui_pointer_names[shape];
    }
    if (link_hover_at(cx, cy, ctrl) && ctrl)
    {
        want = "pointer";
    }
    else if (gui.scrollbar_drag)
    {
        want = "grabbing";
    }
    else if (pane && gui_scrollbar_at(pane, x, y))
    {
        want = "grab";
    }
    else if (!pane)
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
    if (app_needs_compose())
    {
        gui_queue_render(); // (the link under it changed)
    }
}

static void gui_pointer_hide(void)
{
    if (strcmp(gui.pointer ? gui.pointer : "", "none"))
    {
        gui.pointer = "none";
        gtk_widget_set_cursor_from_name(gui.area, "none");
    }
}

static void gui_pointer_update(bool ctrl)
{
    s32 cx, cy;
    gui_mouse_cell(gui.mouse_x, gui.mouse_y, &cx, &cy);
    gui_set_pointer(gui.mouse_x, gui.mouse_y, cx, cy, ctrl);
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
    bool moved = x != gui.mouse_x || y != gui.mouse_y;
    gui.mouse_x = x, gui.mouse_y = y;
    if (!moved && gui.pointer && !strcmp(gui.pointer, "none"))
    {
        return; // (hidden while typing: it shows when it moves)
    }
    if (!gui.started)
    {
        return;
    }
    GdkModifierType st = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(c));
    if (gui.scrollbar_drag)
    {
        Pane *dragged = pane_by_gen(gui.scrollbar_drag);
        if (dragged && (st & GDK_BUTTON1_MASK))
        {
            gui_scrollbar_drag_to(dragged, y);
            gui_after_events();
        }
        else
        {
            gui.scrollbar_drag = 0; // (the release went elsewhere)
        }
        return;
    }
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
    gui_set_pointer(x, y, cx, cy, (st & GDK_CONTROL_MASK) != 0);
    if (cx == gui.last_cx && cy == gui.last_cy)
    {
        return; // (reports are per cell)
    }
    gui.last_cx = cx, gui.last_cy = cy;
    s32 button = st & GDK_BUTTON1_MASK ? 0 : st & GDK_BUTTON2_MASK ? 1 : st & GDK_BUTTON3_MASK ? 2 : 3;
    gui_mouse_send(32 + button + gui_mouse_mods(gui_mods_of(st)), x, y, false, false);
    gui_after_events();
}

// ---------------------------------------------------------------------------
// The right button's menu, as Ghostty's: what is done to the text there and to the pane

static void gui_menu_on_action(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    const char *name = g_action_get_name(G_ACTION(action));
    clear_error();
    if (!strcmp(name, "copy"))
    {
        gui_selection_from_normal(gtk_widget_get_clipboard(gui.area));
    }
    else if (!strcmp(name, "paste"))
    {
        gui_paste(gtk_widget_get_clipboard(gui.area));
    }
    else if (!strcmp(name, "open-link") && gui.menu_link[0] && link_open(gui.menu_link))
    {
        notify_failure(NULL);
    }
    else if (!strcmp(name, "split-right"))
    {
        command_run("vsplit");
    }
    else if (!strcmp(name, "split-down"))
    {
        command_run("split");
    }
    else if (!strcmp(name, "close"))
    {
        command_run("close");
    }
    gui_after_events();
}

static void gui_menu_actions(void)
{
    static const char *const names[] = {"copy", "paste", "open-link", "split-right", "split-down", "close"};
    GSimpleActionGroup *group = g_simple_action_group_new();
    for (u64 i = 0; i < array_count(names); i++)
    {
        GSimpleAction *action = g_simple_action_new(names[i], NULL);
        g_signal_connect(action, "activate", G_CALLBACK(gui_menu_on_action), NULL);
        g_action_map_add_action(G_ACTION_MAP(group), G_ACTION(action));
        g_object_unref(action);
    }
    gtk_widget_insert_action_group(gui.win, "menu", G_ACTION_GROUP(group)); // (above the menu and the frames)
    g_object_unref(group);
}

static void gui_menu_style(void)
{
    if (!gui.area)
    {
        return; // (no window yet: it is styled when it is made)
    }
    GhosttyColorRgb bg = app.theme.background, fg = app.theme.foreground;
    bool dark = 0.2126 * bg.r + 0.7152 * bg.g + 0.0722 * bg.b < 128;
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", dark, NULL);
    if (!gui.menu_css)
    {
        gui.menu_css = gtk_css_provider_new();
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(gui.menu_css),
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    char css[1024];
    snprintf(css, sizeof css,
             "popover.menu > contents { background-color: #%02x%02x%02x; color: #%02x%02x%02x; }\n"
             "popover.menu modelbutton:hover, popover.menu modelbutton:focus "
             "{ background-color: alpha(#%02x%02x%02x, 0.12); }\n"
             "popover.menu separator { background-color: alpha(#%02x%02x%02x, 0.15); }\n",
             bg.r, bg.g, bg.b, fg.r, fg.g, fg.b, fg.r, fg.g, fg.b, fg.r, fg.g, fg.b);
    gtk_css_provider_load_from_string(gui.menu_css, css);
}

// the menu at x, y (the window's points), for the cell cx, cy
static void gui_menu_popup(s32 cx, s32 cy, f64 x, f64 y)
{
    GMenu *menu = g_menu_new(), *text = g_menu_new(), *pane = g_menu_new();
    GhosttySelection sel;
    if (gui_selection_get(&sel))
    {
        g_menu_append(text, "Copy", "menu.copy");
    }
    g_menu_append(text, "Paste", "menu.paste");
    if (!gui_link_at(cx, cy, gui.menu_link, sizeof gui.menu_link))
    {
        gui.menu_link[0] = 0;
    }
    else
    {
        g_menu_append(text, "Open link", "menu.open-link");
    }
    g_menu_append(pane, "Split right", "menu.split-right");
    g_menu_append(pane, "Split down", "menu.split-down");
    g_menu_append(pane, "Close window", "menu.close");
    g_menu_append_section(menu, NULL, G_MENU_MODEL(text));
    g_menu_append_section(menu, NULL, G_MENU_MODEL(pane));
    if (gui.menu)
    {
        gtk_widget_unparent(gui.menu); // (the last one, closed: its action has run)
    }
    gui.menu = gtk_popover_menu_new_from_model_full(G_MENU_MODEL(menu), GTK_POPOVER_MENU_NESTED); // (as Ghostty's)
    gtk_widget_set_parent(gui.menu, gui.box);
    gtk_popover_set_has_arrow(GTK_POPOVER(gui.menu), FALSE);
    gtk_widget_set_halign(gui.menu, GTK_ALIGN_START);
    g_object_unref(text), g_object_unref(pane), g_object_unref(menu);
    graphene_point_t in_area = GRAPHENE_POINT_INIT((f32)x, (f32)y), in_box;
    if (!gtk_widget_compute_point(gui.area, gui.box, &in_area, &in_box))
    {
        in_box = in_area;
    }
    GdkRectangle at = {(s32)in_box.x, (s32)in_box.y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(gui.menu), &at);
    gtk_popover_popup(GTK_POPOVER(gui.menu));
}

static void gui_on_click(GtkGestureClick *g, s32 n, f64 x, f64 y, gpointer user_data)
{
    gtk_widget_grab_focus(gui.area);
    if (!gui.started || app_modal())
    {
        return;
    }
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g));
    gui.menu_click = false; // (the menu can take the release of the click that opened it)
    GhosttyMods mods = gui_mods_of(gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(g)));
    s32 cx, cy;
    gui_mouse_cell(x, y, &cx, &cy);
    Pane *pane = pane_at(cx, cy);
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
    if (button == 1 && pane && gui_scrollbar_at(pane, x, y))
    {
        gui.scrollbar_drag = pane->gen;
        gui_set_pointer(x, y, cx, cy, false);
        gui_scrollbar_drag_to(pane, y);
        gui_after_events();
        return;
    }
    // a program that reads the mouse gets it, unless shift is held (as in Ghostty)
    bool local = pane && (!pane_wants_mouse(pane) || (mods & GHOSTTY_MODS_SHIFT));
    if (button == 1 && local)
    {
        u64 gen = pane->gen;
        gui_mouse_send(0, x, y, false, true);        // (focus the pane)
        app.click_plain = app.click_plain && n == 1; // (a double click selects a word; it doesn't move the cursor)
        GdkEvent *ev = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(g));
        pane = pane_by_gen(gen); // (the user's Lua ran: it can have changed the session)
        if (pane)
        {
            gui_selection_press(pane, x, y, ev ? gdk_event_get_time(ev) : 0, mods);
        }
    }
    else if (button == 3 && local)
    {
        gui_mouse_send(2, x, y, false, true); // (focus the pane)
        gui.menu_click = true;
        gui_menu_popup(cx, cy, x, y);
    }
    else if (button == 2 && local)
    {
        gui_mouse_send(1, x, y, false, true);
        gui_paste(gtk_widget_get_primary_clipboard(gui.area));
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
    if (button == 1 && gui.scrollbar_drag)
    {
        gui.scrollbar_drag = 0;
        gui_pointer_update((mods & GHOSTTY_MODS_CTRL) != 0);
    }
    else if (button == 1 && gui.selecting)
    {
        gui_selection_release(x, y);
        gui_mouse_send(0, x, y, true, true);
    }
    else if (button == 3 && gui.menu_click)
    {
        gui.menu_click = false;
        gui_mouse_send(2, x, y, true, true);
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
    Pane *pane = gui.started ? pane_focused() : NULL;
    if (pane && pane_mode_on(pane->term, GHOSTTY_MODE_FOCUS_EVENT))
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
            shell_quote(&b, path);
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
