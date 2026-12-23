// What the rest of rextty uses from render.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_RENDER_H
#define REXTTY_APPS_GUI_RENDER_H

// a pane's scrollbar (render.c draws it, mouse.c drags it)
typedef struct
{
    s32 x, w;             // the bar, in pixels from the grid's left
    s32 track_y, track_h; // the pane's height, from the grid's top
    s32 thumb_y, thumb_h; // the part in view
    GhosttyTerminalScrollbar rows;
} GuiScrollbar;

static void gui_grid_padding(s32 *left, s32 *top);
// pane p's scrollbar now; false if it doesn't show
static bool gui_scrollbar_of(Pane *pane, GuiScrollbar *bar);
static gboolean gui_on_render(GtkGLArea *area, GdkGLContext *ctx, gpointer user_data);

#endif
