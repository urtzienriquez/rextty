// Which front end runs (a terminal or a window: main.c picks it), and the calls of frontend.h sent to it.

typedef enum
{
    FRONTEND_WINDOW,   // a window of its own (gui/)
    FRONTEND_TERMINAL, // in the terminal it was started in (tui/)
} FrontendKind;

static FrontendKind frontend_kind;

static void frontend_pane_created(Pane *pane)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            gui_pane_created(pane);
            return;
        case FRONTEND_TERMINAL:
            tui_pane_created(pane);
            return;
    }
}

static void frontend_pane_freed(Pane *pane)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            gui_pane_freed(pane);
            return;
        case FRONTEND_TERMINAL:
            tui_pane_freed(pane);
            return;
    }
}

static void frontend_option_defaults(Options *defaults)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            gui_option_defaults(defaults);
            return;
        case FRONTEND_TERMINAL:
            tui_option_defaults(defaults);
            return;
    }
}

static void frontend_set_clipboard(const char *text, u64 length)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            gui_set_clipboard(text, length);
            return;
        case FRONTEND_TERMINAL:
            tui_set_clipboard(text, length);
            return;
    }
}

static bool frontend_font_step(s32 step)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            return gui_font_step(step);
        case FRONTEND_TERMINAL:
            return tui_font_step(step);
    }
    return false;
}

static void frontend_font_changed(void)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            gui_font_changed();
            return;
        case FRONTEND_TERMINAL:
            tui_font_changed();
            return;
    }
}

static bool frontend_has_colors(void)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            return gui_has_colors();
        case FRONTEND_TERMINAL:
            return tui_has_colors();
    }
    return false;
}

static bool frontend_draws_progress(void)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            return true;
        case FRONTEND_TERMINAL:
            return false;
    }
    return false;
}

static bool frontend_draws_pane_cursors(void)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            return true;
        case FRONTEND_TERMINAL:
            return false;
    }
    return false;
}

static bool frontend_has_focus(void)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            return gui.focused;
        case FRONTEND_TERMINAL:
            return true;
    }
    return true;
}

static void frontend_theme_changed(const Theme *theme)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            gui_theme_changed(theme);
            return;
        case FRONTEND_TERMINAL:
            tui_theme_changed(theme);
            return;
    }
}

static void frontend_restore_terminal(void)
{
    switch (frontend_kind)
    {
        case FRONTEND_WINDOW:
            gui_restore_terminal();
            return;
        case FRONTEND_TERMINAL:
            tui_restore_terminal();
            return;
    }
}
