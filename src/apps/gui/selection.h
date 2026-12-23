// What the rest of rextty uses from selection.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_SELECTION_H
#define REXTTY_APPS_GUI_SELECTION_H

static void gui_selection_from_normal(GdkClipboard *cb);
static void gui_selection_clear(void);
static void gui_selection_stop_autoscroll(void);
static void gui_selection_press(Pane *pane, f64 x, f64 y, guint32 time_ms, GhosttyMods mods);
static void gui_selection_drag(f64 x, f64 y, GhosttyMods mods);
static void gui_selection_release(f64 x, f64 y);
// the clipboard; a pane going (frontend.h)
static void gui_set_clipboard(const char *text, u64 n);
static void gui_pane_freed(Pane *pane);

#endif
