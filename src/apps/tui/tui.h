// The terminal front end's interface to its own files.
#ifndef REXTTY_TUI_H
#define REXTTY_TUI_H

// Attach to the session labelled or identified by `name` (created if no
// session has that label), or the server's choice when NULL. Returns the
// exit status.
static s32 tui_run(const char *name);
// the terminal's part of frontend.h (frontend.c calls them; frontend.h says what each does)
static void tui_set_clipboard(const char *text, u64 n);
static void tui_pane_created(Pane *p);
static void tui_pane_freed(Pane *pane);
static void tui_option_defaults(Options *defaults);
static bool tui_font_step(s32 step);
static void tui_font_changed(void);
static bool tui_has_colors(void);
static void tui_theme_changed(const Theme *theme);
static void tui_restore_terminal(void);

#endif
