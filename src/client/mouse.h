// What the rest of rextty uses from mouse.c (the file says what it does).
#ifndef REXTTY_CLIENT_MOUSE_H
#define REXTTY_CLIENT_MOUSE_H

static bool pane_mode_on(GhosttyTerminal t, GhosttyMode mode);
static bool pane_wants_mouse(Pane *pane);
// a button (SGR's code) at a cell of the pane's terminal, as its program reads the mouse
static void mouse_send(Pane *pane, s32 button, bool release, s32 x, s32 y);
static void pane_scroll_focused(s32 lines);
static void pane_resize_focused(s32 dx, s32 dy);
static void pane_focus_block(const char *id);
static void mouse_handle(const Mouse *m);

#endif
