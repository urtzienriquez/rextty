// What the rest of rextty uses from normal_draw.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_DRAW_H
#define REXTTY_MODES_NORMAL_DRAW_H

// the yank's light goes out when its time is up (wake: when it next needs to run)
static void normal_tick(f64 now, f64 *wake);
// its search matches and the yank's light, over the cells just drawn
static void normal_after_draw(Pane *pane);
// the cursor (app.cursor_x/y)
static void normal_compose(void);
// the row of NORMAL's cursor in the pane's terminal as it is scrolled; false if NORMAL isn't on it
static bool normal_point_in_view(const Pane *pane, s32 *x, s32 *y);
// NORMAL's cursor: its pane (gen) and its cell in the pane's view; false if NORMAL is off or the cursor out of view
static bool normal_cursor_in_view(u64 *gen, s32 *x, s32 *y);
// NORMAL's (or VISUAL's) parts of the mode's status; false when not in NORMAL's text
static bool normal_status(ModeStatus *status);

#endif
