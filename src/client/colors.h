// What the rest of rextty uses from colors.c (the file says what it does).
#ifndef REXTTY_CLIENT_COLORS_H
#define REXTTY_CLIENT_COLORS_H

// (the frontend's colors are known: the GUI's theme, or the host's answers) // the
static bool app_theme_known(void);
static void app_theme_pane(const Pane *pane);
// the colors shown, to Rex's terminals too (scheme: 1 dark, 2 light, 0 from the background)
static void app_theme(const GhosttyColorRgb *fg, const GhosttyColorRgb *bg, const GhosttyColorRgb *cursor,
                      const GhosttyColorRgb pal[16], s32 scheme);

#endif
