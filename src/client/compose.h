// What the rest of rextty uses from compose.c (the file says what it does).
#ifndef REXTTY_CLIENT_COMPOSE_H
#define REXTTY_CLIENT_COMPOSE_H

// true if the title changed
static bool app_title(char *out, u64 n);
// the cursor a pane without the focus shows, in its view (false: none)
static bool pane_cursor_unfocused(Pane *pane, s32 *x, s32 *y);
// into app.scr; true if it changed
static bool app_compose(bool *held_out);

#endif
