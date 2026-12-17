// What the rest of rextty uses from normal_edit.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_EDIT_H
#define REXTTY_MODES_NORMAL_EDIT_H

// NORMAL mode is back on a pane (normal_begin first): what was typed after the last change is taken, for ., and its
// cursor goes on the character before the shell's (back_one), or on the command's last when the shell's is after it
static void normal_edit_entered(bool back_one);
// an operator other than y (OP_DELETE...) on cells a..b, in order, b included (mode: V_CHAR, V_LINE or V_BLOCK)
static void normal_edit_range(s32 op, Point a, Point b, s32 mode);
// an operator on the selection, which ends
static void normal_edit_selection(s32 op);
// x X s S C D r ~ p P u, and i a I A
static void normal_edit_command(s32 cmd, s32 count, u32 ch);
// . (a count: in place of the change's)
static void normal_edit_repeat(s32 count);
// a NORMAL command starts: what it is, for .
static void normal_edit_begin(s32 cmd, s32 count, u32 ch);
// a key for NORMAL mode while a change isn't drawn yet: kept, and typed again after (false: it goes on now)
static bool normal_edit_holds_key(Key key, const u8 *raw, u64 raw_length);
// the pane NORMAL mode is on drew something (normal_begin first); whether a change is being drawn (NORMAL mode's
// cursor follows the shell's)
static bool normal_edit_on_output(void);
// from app_tick: keys kept go on once the change shows; when it is due again (0: nothing waits)
static f64 normal_edit_tick(void);
// rextty ends: the command line's undo history goes
static void normal_edit_free(void);

#endif
