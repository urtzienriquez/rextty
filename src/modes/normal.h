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
// a pane's own keys (|bufferplugin|), or every pane's (pane ""); del: true if it was bound there; clear: every one of a
// pane
static s32 normal_map_set_pane(const char *pane, const char *modes, const char *lhs, const char *rhs, s32 lua_ref,
                               const char *desc);
static bool normal_map_del_pane(const char *pane, const char *modes, const char *lhs);
static void normal_map_clear_pane(const char *pane);
static void normal_binds_free(void);

#endif
