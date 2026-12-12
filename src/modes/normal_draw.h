// What the rest of rextty uses from normal_draw.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_DRAW_H
#define REXTTY_MODES_NORMAL_DRAW_H

// its search matches, over the cells just drawn
static void normal_after_draw(Pane *p);
// the cursor (app.cursor_x/y)
static void normal_compose(void);
// NORMAL's (or VISUAL's) parts of the mode's status; false when not in NORMAL's text
static bool normal_status(ModeStatus *status);

#endif
