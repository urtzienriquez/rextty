// The frontend.h functions for the tests: no front end, so none of them does anything.

static void frontend_pane_created(Pane *pane)
{
}

static void frontend_pane_freed(Pane *pane)
{
}

static void frontend_option_defaults(Options *defaults)
{
}

static void frontend_set_clipboard(const char *text, u64 length)
{
}

static bool frontend_font_step(s32 step)
{
    return false;
}

static void frontend_font_changed(void)
{
}

static bool frontend_has_colors(void)
{
    return true;
}

static bool frontend_draws_progress(void)
{
    return false;
}

static bool frontend_draws_pane_cursors(void)
{
    return false;
}

static bool frontend_has_focus(void)
{
    return true;
}

static void frontend_theme_changed(const Theme *theme)
{
}

static void frontend_restore_terminal(void)
{
}
