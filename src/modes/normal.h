// What the rest of rextty uses from normal.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_H
#define REXTTY_MODES_NORMAL_H

// a cell of the terminal's whole screen: y counts rows from the top of the scrollback
typedef struct
{
    s32 x, y;
} Point;

static s32 normal_point_compare(Point a, Point b);
static Key normal_canonical_key(Key k);
static void normal_binds_default(void);
static bool normal_is_command(const char *name);
// take a default key away from a mode (n, v or o); false: there is none
static bool normal_default_remove(char mode, const char *lhs);
static void normal_binds_free(void);

#endif
