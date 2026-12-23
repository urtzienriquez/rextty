// What the rest of rextty uses from viewport.c (the file says what it does).
#ifndef REXTTY_TERMINAL_VIEWPORT_H
#define REXTTY_TERMINAL_VIEWPORT_H

// which cells the window shows, for this frame (Pane.view_rows)
static void viewport_update(Pane *pane);
// a cell of the terminal's view to the window's, which may be outside it; and whether it is in it
static void viewport_place(const Pane *pane, s32 *x, s32 *y);
static bool viewport_to_window(const Pane *pane, s32 *x, s32 *y);
// a cell of the window to the terminal's view
static void viewport_from_window(const Pane *pane, s32 *x, s32 *y);
// the first and last of the view's rows that the window shows
static void viewport_visible(const Pane *pane, s32 *first, s32 *last);

#endif
