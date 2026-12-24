// The window: the font, the GL area, and starting the client.

static void gui_load_font(void)
{
    f64 scale = gui.scale > 0 ? gui.scale : 1;
    static char loaded_family[sizeof app.opt.font_family]; // (the last one that could be)
    static f64 loaded_size;
    if (font_init(app.opt.font_family, app.opt.font_size, scale))
    {
        fprintf(stderr, "rextty: %s\n", error_message());
        if (!loaded_size)
        {
            exit(1);
        }
        notify_failure("font: ");
        copy_text(app.opt.font_family, sizeof app.opt.font_family, loaded_family);
        app.opt.font_size = loaded_size;
        if (font_init(app.opt.font_family, app.opt.font_size, scale))
        {
            die("%s", error_message());
        }
    }
    copy_text(loaded_family, sizeof loaded_family, app.opt.font_family);
    loaded_size = app.opt.font_size;
    font_set_features(app.opt.font_features);
    if (gui.row_ok)
    {
        memset(gui.row_ok, 0, (u64)gui.rows * sizeof *gui.row_ok); // (every row again)
    }
}

static void gui_on_realize(GtkGLArea *area, gpointer user_data)
{
    gtk_gl_area_make_current(area);
    if (gtk_gl_area_get_error(area))
    {
        fprintf(stderr, "rextty: %s\n", gtk_gl_area_get_error(area)->message);
        gui.status = 1;
        gui_quit();
        return;
    }
    if (gl_init())
    {
        gl_free(); // (the programs it made before the one that failed; it takes zero handles)
        fprintf(stderr, "rextty: %s\n", error_message());
        gui.status = 1;
        gui_quit();
        return;
    }
    gui.gl_ok = true;
}

static void gui_on_unrealize(GtkGLArea *area, gpointer user_data)
{
    gtk_gl_area_make_current(area);
    gui_images_free();
    for (s32 i = 0; i < gui.color_tex_count; i++)
    {
        gl_image_delete(gui.color_tex[i]);
    }
    gui.color_tex_count = 0;
    if (gui.gl_ok)
    {
        gl_free();
    }
    gui.gl_ok = false;
}

static void gui_start(void)
{
    gui.started = true;
    if (app_start(gui.session_name))
    {
        fprintf(stderr, "rextty: %s\n", error_message());
        gui.status = 1;
        gui_quit();
        return;
    }
    gui.src = g_source_new(&gui_source_funcs, sizeof(GSource));
    // Below GTK's redraw: a flood keeps the streams readable all the time, and at the default priority they won
    // every turn of the loop, so the frame clock waited (22 frames in 2 s of unicode output). Here a frame goes
    // out when it's due and the output is read between frames; input events still come first.
    g_source_set_priority(gui.src, GDK_PRIORITY_REDRAW + 1);
    g_source_attach(gui.src, NULL);
    gui_after_events();
}

// the font loaded again, and the grid laid out for its cells
static void gui_font_reload(void)
{
    gui_load_font();
    const Metrics *m = font_metrics();
    if (gui.width > 0 && gui.height > 0)
    {
        app_resize(MAX(gui.width / m->cell_w, 2), MAX(gui.height / m->cell_h, 2), m->cell_w, m->cell_h);
    }
    gui_queue_render();
}

// zoom: the font a point bigger or smaller (as Ghostty), or back to the size the options set; rextty.opt.font_size
// says the size shown
static f64 gui_base_font_size;

static bool gui_font_step(s32 step)
{
    if (!gui_base_font_size)
    {
        gui_base_font_size = app.opt.font_size;
    }
    f64 size = step ? app.opt.font_size + step : gui_base_font_size;
    size = MAX(4, MIN(size, 96));
    if (size == app.opt.font_size)
    {
        return true;
    }
    app.opt.font_size = size;
    gui_font_reload();
    notify(false, "font %g pt (%d%%)", size, (s32)lround(size * 100 / gui_base_font_size));
    return true; // (no app_tick here: this runs inside a command, maybe from Lua; the event that ran it ticks after)
}

static void gui_font_changed(void)
{
    gui_base_font_size = app.opt.font_size;
    gui_font_reload();
}

static void gui_on_resize(GtkGLArea *area, s32 w, s32 h, gpointer user_data)
{
    s32 sw = gtk_widget_get_width(GTK_WIDGET(area));
    f64 scale = sw > 0 ? (f64)w / sw : 1;
    gui.width = w, gui.height = h;
    if (fabs(scale - gui.scale) > 0.01)
    { // a new display scale: the glyphs again, at the new size
        gui.scale = scale;
        gui_load_font();
    }
    const Metrics *m = font_metrics();
    app_resize(MAX(w / m->cell_w, 2), MAX(h / m->cell_h, 2), m->cell_w, m->cell_h);
    if (!gui.started)
    {
        gui_start(); // (now that we know how big it is)
    }
    else
    {
        gui_after_events();
    }
    gui_queue_render();
}

static gboolean gui_on_close(GtkWindow *w, gpointer user_data)
{
    gui_quit(); // (the session goes on in Rex)
    return TRUE;
}

static gboolean gui_on_signal(gpointer user_data)
{
    gui_quit(); // (a clean exit: everything freed)
    return G_SOURCE_CONTINUE;
}
