// What the rest of rextty uses from render.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_RENDER_H
#define REXTTY_APPS_GUI_RENDER_H

static void gui_grid_padding(s32 *left, s32 *top);
static gboolean gui_on_render(GtkGLArea *area, GdkGLContext *ctx, gpointer user_data);

#endif
