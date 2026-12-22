// What every test includes: the count of failures, and the frontend.h functions (no front end, so none of them does
// anything).

static s32 failures; // what each test counts, and exits with

#define CHECK(what, cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            printf("FAIL %s\n", what);                                                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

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

static bool frontend_draws_pixels(void)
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
