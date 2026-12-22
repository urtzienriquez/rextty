// What the rest of rextty uses from normal_motions.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_MOTIONS_H
#define REXTTY_MODES_NORMAL_MOTIONS_H

static bool normal_motion(s32 cmd, Point p, s32 count, u32 ch, Point *out);
static bool normal_object(s32 cmd, Point p, Point *a, Point *b, bool *linewise);
static void normal_yank_range(Point a, Point b, s32 mode);
static void normal_after_yank(Point start);
// the WORD under the cursor (K)
static bool normal_word_under_cursor(bool big, char *out, u64 n);

#endif
