// The window front end: its state, and starting and ending it. It runs the same core as rextty in a terminal
// (sessions, tabs, splits, floats, the keymap and init.lua), and shows the core's screen with Ghostty-style
// rendering: GTK 4, OpenGL, FreeType and HarfBuzz. The window adds its own keyboard (libghostty-vt's key encoder),
// text selection (Ghostty's gestures) and clipboard.

// a stream (its fd) GLib's main loop watches, and GLib's tag for it
typedef struct
{
    gpointer tag;
    s32 fd;
} GuiWatch;

static struct
{
    Arena *arena;      // the window's, while it runs: the lists that grow (frames, images, the event sources)
    Arena *grid_arena; // the row cache, until the next resize
    GtkApplication *gapp;
    GtkWidget *win, *area;
    GtkIMContext *im;
    const char *session_name;
    bool started;
    s32 status;

    // the core's events inside GLib's main loop
    GSource *src;
    GuiWatch *watches; // the streams GLib watches for it
    s32 watch_count, watch_capacity;
    gint64 deadline; // when app_tick is due (monotonic µs)

    // keyboard
    KeyEncoder keys;
    bool keys_down[256];
    char im_text[128]; // what the input method committed during this key press
    bool in_key, composing;

    // mouse
    f64 mouse_x, mouse_y;
    s32 last_cx, last_cy; // the cell of the last motion we passed on
    f64 scroll_acc;
    const char *pointer; // the pointer's shape now
    // the right button's menu
    GtkWidget *box;                     // the window's child: the frames, and the menu when it shows
    GtkWidget *menu;                    // its popover (a new one each time: its size is the menu's)
    GtkCssProvider *menu_css;           // its colours, the theme's
    bool menu_click;                    // the right button went down for it (its release goes nowhere)
    char menu_link[LINK_MAX_BYTES + 1]; // the link under the click ("": none)
    // selecting text in a pane (libghostty-vt's gestures, as in Ghostty)
    GhosttySelectionGesture sel;
    GhosttySelectionGestureEvent sel_press, sel_drag, sel_release, sel_tick;
    Pane *sel_pane;   // the pane the gesture belongs to
    bool selecting;   // the left button is down for a selection
    guint autoscroll; // a timer while dragging past the pane's top or bottom

    // drawing
    bool gl_ok, focused;
    s32 width, height; // the drawable, in pixels
    f64 scale;
    s32 cols, rows; // of the row cache
    Row *row_cache;
    ScreenCell *built; // the screen as the cache was built from it
    bool *row_ok;
    s32 built_cursor_x, built_cursor_y;
    u32 *bg;
    CellText *frame;
    s32 frame_count, frame_capacity;
    guint hold_timer;
    // plain colours (scrollbars, progress bars): a pixel of each, and its colour (RGBA, as the frame's bytes)
    u32 color_tex[32], color_of_tex[32];
    s32 color_tex_count;
    // the panes' scrollbars and the tabs' progress
    guint scrollbar_timer; // a frame when one is to go
    guint progress_timer;  // the next frame of a busy tab's bar
    u64 scrollbar_drag;    // the pane whose bar is dragged (its gen; 0: none)
} gui;

// (a window leaves no terminal to give back)
static void gui_queue_render(void)
{
    if (gui.area)
    {
        gtk_gl_area_queue_render(GTK_GL_AREA(gui.area));
    }
}

static void gui_quit(void)
{
    app.quit = true;
    app_leave(); // (while the window is still there, for what its autocmds do)
    if (gui.gapp)
    {
        g_application_quit(G_APPLICATION(gui.gapp));
    }
}

// after the core did something: its timers, and a frame if the screen changed
static void gui_after_events(void)
{
    s32 ms = app_tick();
    gui.deadline = g_get_monotonic_time() + (gint64)ms * 1000;
    if (app.quit)
    {
        gui_quit();
        return;
    }
    if (app_needs_compose())
    {
        gui_queue_render();
    }
}

static void gui_on_activate(GtkApplication *gapp, gpointer user_data)
{
    // GTK set the desktop's locale: numbers stay C's ("0.5", not "0,5"), as JSON and Lua read and write them
    setlocale(LC_NUMERIC, "C");
    gui.win = gtk_application_window_new(gapp);
    gtk_window_set_title(GTK_WINDOW(gui.win), "rextty");
    const Metrics *m = font_metrics();
    gtk_window_set_default_size(GTK_WINDOW(gui.win), 110 * m->cell_w, 32 * m->cell_h);
    g_signal_connect(gui.win, "close-request", G_CALLBACK(gui_on_close), NULL);
    gui.area = gtk_gl_area_new();
    gtk_gl_area_set_required_version(GTK_GL_AREA(gui.area), 4, 3);
    gtk_gl_area_set_allowed_apis(GTK_GL_AREA(gui.area), GDK_GL_API_GL);
    gtk_gl_area_set_auto_render(GTK_GL_AREA(gui.area), FALSE);
    gtk_widget_set_focusable(gui.area, TRUE);
    gtk_widget_set_hexpand(gui.area, TRUE);
    gtk_widget_set_vexpand(gui.area, TRUE);
    g_signal_connect(gui.area, "realize", G_CALLBACK(gui_on_realize), NULL);
    g_signal_connect(gui.area, "unrealize", G_CALLBACK(gui_on_unrealize), NULL);
    g_signal_connect(gui.area, "render", G_CALLBACK(gui_on_render), NULL);
    g_signal_connect(gui.area, "resize", G_CALLBACK(gui_on_resize), NULL);

    gui.im = gtk_im_multicontext_new();
    gtk_im_context_set_client_widget(gui.im, gui.area);
    gtk_im_context_set_use_preedit(gui.im, FALSE);
    g_signal_connect(gui.im, "commit", G_CALLBACK(gui_on_im_commit), NULL);
    g_signal_connect(gui.im, "preedit-changed", G_CALLBACK(gui_on_preedit_changed), NULL);

    GtkEventController *k = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(k, GTK_PHASE_CAPTURE);
    g_signal_connect(k, "key-pressed", G_CALLBACK(gui_on_key_pressed), NULL);
    g_signal_connect(k, "key-released", G_CALLBACK(gui_on_key_released), NULL);
    gtk_widget_add_controller(gui.area, k);
    GtkEventController *f = gtk_event_controller_focus_new();
    g_signal_connect(f, "enter", G_CALLBACK(gui_on_focus), (gpointer)1);
    g_signal_connect(f, "leave", G_CALLBACK(gui_on_focus), NULL);
    gtk_widget_add_controller(gui.area, f);
    GtkEventController *s =
        gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL | GTK_EVENT_CONTROLLER_SCROLL_DISCRETE);
    g_signal_connect(s, "scroll", G_CALLBACK(gui_on_scroll), NULL);
    gtk_widget_add_controller(gui.area, s);
    GtkEventController *mo = gtk_event_controller_motion_new();
    g_signal_connect(mo, "motion", G_CALLBACK(gui_on_motion), NULL);
    gtk_widget_add_controller(gui.area, mo);
    GtkGesture *cl = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(cl), 0);
    g_signal_connect(cl, "pressed", G_CALLBACK(gui_on_click), NULL);
    g_signal_connect(cl, "released", G_CALLBACK(gui_on_release), NULL);
    gtk_widget_add_controller(gui.area, GTK_EVENT_CONTROLLER(cl));
    GtkDropTarget *drop = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
    g_signal_connect(drop, "drop", G_CALLBACK(gui_on_drop), NULL);
    gtk_widget_add_controller(gui.area, GTK_EVENT_CONTROLLER(drop));
    gui_menu_actions();
    gui_menu_style();

    // The frames go to a subsurface of their own, as Ghostty's do: the window's surface is committed only when the
    // window changes, not 144 times a second. qtile re-places a window in Python on every commit of its surface,
    // and that made it stop for about 100 ms every 20 s or so of output (no frame of any window shown); GTK also
    // skips composing the frame into the window. The window is opaque, so the subsurface has black behind it.
    GtkWidget *offload = gtk_graphics_offload_new(gui.area);
    gtk_graphics_offload_set_black_background(GTK_GRAPHICS_OFFLOAD(offload), TRUE);
    gui.box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0); // (and the menu, as Ghostty's: a popover beside the frames)
    gtk_widget_set_hexpand(offload, TRUE), gtk_widget_set_vexpand(offload, TRUE);
    gtk_box_append(GTK_BOX(gui.box), offload);
    gtk_window_set_child(GTK_WINDOW(gui.win), gui.box);
    gtk_window_present(GTK_WINDOW(gui.win));
    gtk_widget_grab_focus(gui.area);
}

// Run in a window of its own: attach to the session labelled or identified by name (created if no session has that
// label), or the server's choice when NULL. Returns the exit status.
static s32 gui_run(const char *name)
{
    gui.arena = arena_create(256 * 1024);
    gui.session_name = name;
    gui.built_cursor_x = gui.built_cursor_y = -1;
    gui.last_cx = gui.last_cy = -1;
    // as Ghostty does: no Vulkan in GTK (it can conflict with our OpenGL, and starting it can
    // take long, e.g. waking a second GPU)
    setenv("GDK_DISABLE", "vulkan", 1);
    options_default();
    scheme_watch();
    theme_apply(); // (the defaults' until init.lua is read: gui_start)
    gui.scale = 1;
    gui_load_font();
    if (keyenc_init(&gui.keys) || ghostty_selection_gesture_new(NULL, &gui.sel) != GHOSTTY_SUCCESS ||
        ghostty_selection_gesture_event_new(NULL, &gui.sel_press, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS) !=
            GHOSTTY_SUCCESS ||
        ghostty_selection_gesture_event_new(NULL, &gui.sel_drag, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG) !=
            GHOSTTY_SUCCESS ||
        ghostty_selection_gesture_event_new(NULL, &gui.sel_release, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE) !=
            GHOSTTY_SUCCESS ||
        ghostty_selection_gesture_event_new(NULL, &gui.sel_tick,
                                            GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_AUTOSCROLL_TICK) != GHOSTTY_SUCCESS)
    {
        die("out of memory");
    }
    gui.gapp = gtk_application_new("dev.rextty", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(gui.gapp, "activate", G_CALLBACK(gui_on_activate), NULL);
    guint sig[3] = {g_unix_signal_add(SIGTERM, gui_on_signal, NULL), g_unix_signal_add(SIGINT, gui_on_signal, NULL),
                    g_unix_signal_add(SIGHUP, gui_on_signal, NULL)};
    char *args[] = {"rextty", NULL}; // (GTK doesn't get our arguments)
    g_application_run(G_APPLICATION(gui.gapp), 1, args);
    // everything we made, so leak checkers see nothing
    for (s32 i = 0; i < 3; i++)
    {
        g_source_remove(sig[i]);
    }
    if (gui.hold_timer)
    {
        g_source_remove(gui.hold_timer);
    }
    gui_selection_stop_autoscroll();
    if (gui.src)
    {
        g_source_destroy(gui.src);
        g_source_unref(gui.src);
    }
    if (app.exit_msg[0])
    {
        LOG("%s", app.exit_msg);
    }
    if (gui.started)
    {
        app_finish(); // (lets go of the panes: frontend_pane_freed resets the gesture first)
    }
    else
    {
        screen_free(&app.scr);
    }
    ghostty_selection_gesture_free(gui.sel, NULL);
    g_object_unref(gui.gapp);
    if (gui.im)
    {
        g_object_unref(gui.im);
    }
    keyenc_free(&gui.keys);
    ghostty_selection_gesture_event_free(gui.sel_tick);
    ghostty_selection_gesture_event_free(gui.sel_release);
    ghostty_selection_gesture_event_free(gui.sel_drag);
    ghostty_selection_gesture_event_free(gui.sel_press);
    arena_release(gui.grid_arena);
    arena_release(gui.arena);
    font_finish();
    return gui.status;
}
