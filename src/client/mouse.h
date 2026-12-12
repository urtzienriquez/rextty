// What the rest of rextty uses from mouse.c (the file says what it does).
#ifndef REXTTY_CLIENT_MOUSE_H
#define REXTTY_CLIENT_MOUSE_H

static bool pane_mode_on(GhosttyTerminal t, GhosttyMode mode);
static bool pane_wants_mouse(Pane *p);
static void pane_scroll_focused(s32 lines);
static void pane_resize_focused(s32 dx, s32 dy);
static void pane_focus_block(const char *id);
static void mouse_handle(const Mouse *m);

#endif
