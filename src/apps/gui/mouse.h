// What the rest of rextty uses from mouse.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_MOUSE_H
#define REXTTY_APPS_GUI_MOUSE_H

static gboolean gui_on_scroll(GtkEventControllerScroll *c, f64 dx, f64 dy, gpointer user_data);
static void gui_on_motion(GtkEventControllerMotion *c, f64 x, f64 y, gpointer user_data);
static void gui_on_click(GtkGestureClick *g, s32 n, f64 x, f64 y, gpointer user_data);
static void gui_on_release(GtkGestureClick *g, s32 n, f64 x, f64 y, gpointer user_data);
static void gui_on_focus(GtkEventControllerFocus *c, gpointer in);
static gboolean gui_on_drop(GtkDropTarget *target, const GValue *value, f64 x, f64 y, gpointer user_data);

#endif
