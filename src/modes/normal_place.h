// What the rest of rextty uses from normal_place.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_PLACE_H
#define REXTTY_MODES_NORMAL_PLACE_H

// let go of a window's place (its terminal goes, or it is typed in)
static void normal_place_drop(Pane *pane);
// NORMAL mode leaves its window, and comes back to it (normal_begin first)
static void normal_place_keep(void);
static bool normal_place_restore(void);
// the program cleared the text the kept cursor was on
static bool normal_place_is_lost(const Pane *pane, u64 rows);
// where a window's kept cursor is in its view (false: none there)
static bool normal_place_in_view(Pane *pane, s32 *x, s32 *y);
// around a resize of its terminal, around its output, and before a frame: the cursor goes back on its text
static void normal_place_resize_begin(Pane *pane);
static void normal_place_resize_end(Pane *pane);
static void normal_place_before_output(Pane *pane);
static void normal_place_after_output(Pane *pane);
static void normal_place_before_frame(void);
// a second window on a buffer starts where another is
static void normal_place_copy(Pane *to, const Pane *from);

#endif
