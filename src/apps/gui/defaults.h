// What the rest of rextty uses from defaults.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_DEFAULTS_H
#define REXTTY_APPS_GUI_DEFAULTS_H

// the window's part of frontend.h: its option defaults, a pane's colours, and the theme
static void gui_option_defaults(Options *o);
static void gui_pane_created(Pane *p);
static bool gui_has_colors(void);
static void gui_theme_changed(const Theme *theme);

#endif
