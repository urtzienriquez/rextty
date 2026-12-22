// What the shared code asks of the front end it runs in. Each front end (apps/tui, apps/gui)
// defines every one of these; the tests define them in tests/frontend_none.c.
#ifndef REXTTY_FRONTEND_H
#define REXTTY_FRONTEND_H

// a pane's terminal exists: give it the front end's colors (Rex's programs ask for them)
static void frontend_pane_created(Pane *pane);
// a pane's terminal is going: let go of anything that points into it
static void frontend_pane_freed(Pane *pane);
// the front end's own defaults for the options, after rextty's (init.lua comes after both)
static void frontend_option_defaults(Options *defaults);
// put text on the clipboard
static void frontend_set_clipboard(const char *text, u64 length);
// the font a point bigger (1), smaller (-1) or back to its configured size (0); false if
// the front end has no font of its own (a terminal's font is the terminal's)
static bool frontend_font_step(s32 step);
// the font options changed (rextty.opt.font_*): load the font again (a terminal's font is the terminal's)
static void frontend_font_changed(void);
// the theme shown changed (NULL: none, the front end's own colours): draw with it
static void frontend_theme_changed(const Theme *theme);
// whether the front end is a window that draws in pixels: a tab's progress and the cursors of the panes without the
// focus (hollow boxes) are its work, else they are drawn in cells; and it has no colours of its own to show with no
// theme, as a host terminal has
static bool frontend_draws_pixels(void);
// whether the person is looking at rextty: its window has the focus (a terminal: always, it doesn't always say)
static bool frontend_has_focus(void);
// give the host terminal back as it was, before an error ends the program
static void frontend_restore_terminal(void);

#endif
