// What the rest of rextty uses from normal_draw.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_DRAW_H
#define REXTTY_MODES_NORMAL_DRAW_H

// the yank's light goes out when its time is up (wake: when it next needs to run)
static void normal_tick(f64 now, f64 *wake);
// its search matches and the yank's light, over the cells just drawn
static void normal_after_draw(Pane *p);
// the cursor (app.cursor_x/y)
static void normal_compose(void);
// NORMAL's (or VISUAL's) parts of the mode's status; false when not in NORMAL's text
static bool normal_status(ModeStatus *status);

#endif
