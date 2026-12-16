// What the rest of rextty uses from mouse.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_MOUSE_H
#define REXTTY_APPS_GUI_MOUSE_H

// no pointer while typing (it comes back when it moves)
static void gui_pointer_hide(void);
// the pointer's shape and the link under it again: ctrl went down or up
static void gui_pointer_update(bool ctrl);
static gboolean gui_on_scroll(GtkEventControllerScroll *c, f64 dx, f64 dy, gpointer user_data);
static void gui_on_motion(GtkEventControllerMotion *c, f64 x, f64 y, gpointer user_data);
// the actions of the right button's menu (copy, paste, open a link, split, close), on the window
static void gui_menu_actions(void);
// the menu in the theme's colours, and GTK's own light or dark as the theme is
static void gui_menu_style(void);
static void gui_on_click(GtkGestureClick *g, s32 n, f64 x, f64 y, gpointer user_data);
static void gui_on_release(GtkGestureClick *g, s32 n, f64 x, f64 y, gpointer user_data);
static void gui_on_focus(GtkEventControllerFocus *c, gpointer in);
static gboolean gui_on_drop(GtkDropTarget *target, const GValue *value, f64 x, f64 y, gpointer user_data);

#endif
