// The window's side of rextty's options and themes: its own defaults, and drawing with the theme shown.

static void gui_option_defaults(Options *o)
{
    o->bar = 1; // tabs on top
}

static void gui_pane_created(Pane *p)
{ // (a new pane: Rex's terminal hears the colors too)
    theme_mirror_pane(p);
    app_theme_pane(p);
}

static bool gui_has_colors(void)
{
    return false; // (no theme: nvim_dark or nvim_light, themes.c)
}

static void gui_theme_changed(const Theme *theme)
{
    // every row built again: the cells are the same (palette indices), their colors aren't
    if (gui.row_ok)
    {
        memset(gui.row_ok, 0, (u64)gui.rows * sizeof *gui.row_ok);
    }
    gui_menu_style();
    gui_queue_render();
}
