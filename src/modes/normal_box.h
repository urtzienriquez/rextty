// What the rest of rextty uses from normal_box.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_BOX_H
#define REXTTY_MODES_NORMAL_BOX_H

// (normal_begin first, and normal_walk_has_text_box)
// an operator other than y on cells a..b, in order, b included (mode: V_CHAR, V_LINE or V_BLOCK)
static void normal_box_range(s32 op, Point a, Point b, s32 mode);
// x X s S C D r ~ p P u <C-r>, and i a I A
static void normal_box_command(s32 cmd, s32 count, u32 ch);
// the program drew something, or normal_walk_due came: the next keys. False once it is done.
static bool normal_box_step(void);
// a change is done, NORMAL mode going on: its cursor goes where the change leaves it (false: there was none)
static bool normal_box_place_cursor(void);
// NORMAL mode is back on the pane: what was typed is taken, for . and u
static void normal_box_entered(void);
// rextty ends
static void normal_box_free(void);

#endif
