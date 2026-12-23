// The colors the frontend shows (Ghostty's theme in the GUI, the host terminal's in the
// TUI), given to Rex's terminals: programs that ask (OSC 10/11, mode 2031: Neovim's
// background) get them, and hear when they change

static struct
{
    bool on;
    GhosttyColorRgb fg, bg, cursor, pal[16];
    s32 scheme; // 1 dark, 2 light, 0: from the background
} app_shown_theme;

static bool app_theme_known(void)
{
    return app_shown_theme.on;
}

static void app_theme_pane(const Pane *pane)
{
    if (!app_shown_theme.on || !pane || !pane->block_id[0] || pane_is_second(pane)) // (the block's own window tells it)
    {
        return;
    }
    f64 lum = (0.2126 * app_shown_theme.bg.r + 0.7152 * app_shown_theme.bg.g + 0.0722 * app_shown_theme.bg.b) / 255;
    bool dark = app_shown_theme.scheme ? app_shown_theme.scheme == 1 : lum < 0.5;
    Buffer b = {0};
    buffer_printf(&b,
                  "{\"foreground\":\"#%02x%02x%02x\",\"background\":\"#%02x%02x%02x\",\"cursor\":\"#%02x%02x%02x\","
                  "\"scheme\":\"%s\",\"palette\":[",
                  app_shown_theme.fg.r, app_shown_theme.fg.g, app_shown_theme.fg.b, app_shown_theme.bg.r,
                  app_shown_theme.bg.g, app_shown_theme.bg.b, app_shown_theme.cursor.r, app_shown_theme.cursor.g,
                  app_shown_theme.cursor.b, dark ? "dark" : "light");
    for (s32 i = 0; i < 16; i++)
    {
        buffer_printf(&b, "%s\"%d=#%02x%02x%02x\"", i ? "," : "", i, app_shown_theme.pal[i].r, app_shown_theme.pal[i].g,
                      app_shown_theme.pal[i].b);
    }
    buffer_append_text(&b, "]}");
    pane_block_method_with(pane->block_id, "set_theme", (char *)b.p, NULL, NULL, 0);
    buffer_free(&b);
}

static void app_theme(const GhosttyColorRgb *fg, const GhosttyColorRgb *bg, const GhosttyColorRgb *cursor,
                      const GhosttyColorRgb pal[16], s32 scheme)
{
    if (app_shown_theme.on && !memcmp(&app_shown_theme.fg, fg, sizeof *fg) &&
        !memcmp(&app_shown_theme.bg, bg, sizeof *bg) && !memcmp(&app_shown_theme.cursor, cursor, sizeof *cursor) &&
        !memcmp(app_shown_theme.pal, pal, sizeof app_shown_theme.pal) && app_shown_theme.scheme == scheme)
    {
        return; // (the same again: nothing to tell)
    }
    app_shown_theme.on = true;
    app_shown_theme.fg = *fg, app_shown_theme.bg = *bg, app_shown_theme.cursor = *cursor,
    app_shown_theme.scheme = scheme;
    memcpy(app_shown_theme.pal, pal, sizeof app_shown_theme.pal);
    for (s32 i = 0; i < app.pane_count; i++)
    {
        app_theme_pane(app.panes[i]);
    }
}
