// What the rest of rextty uses from window.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_WINDOW_H
#define REXTTY_APPS_GUI_WINDOW_H

static void gui_load_font(void);
static void gui_on_realize(GtkGLArea *area, gpointer user_data);
static void gui_on_unrealize(GtkGLArea *area, gpointer user_data);
static void gui_on_resize(GtkGLArea *area, s32 w, s32 h, gpointer user_data);
static gboolean gui_on_close(GtkWindow *w, gpointer user_data);
static gboolean gui_on_signal(gpointer user_data);
// the font a step bigger or smaller; the font options changed (frontend.h)
static bool gui_font_step(s32 step);
static void gui_font_changed(void);

#endif
