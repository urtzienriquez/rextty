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
static s32 normal_map_set(const char *lhs, const char *command, s32 lua_ref, const char *desc);
static s32 normal_map_set_modes(const char *modes, const char *lhs, const char *command, s32 lua_ref, const char *desc);
// true if it was bound there
static bool normal_map_del_modes(const char *modes, const char *lhs);
// a pane's own keys (|paneplugin|); every one of a pane
static s32 normal_map_set_pane(const char *pane, const char *modes, const char *lhs, const char *rhs, s32 lua_ref,
                               const char *desc);
static bool normal_map_del_pane(const char *pane, const char *modes, const char *lhs);
static void normal_map_clear_pane(const char *pane);
static void normal_binds_free(void);
static void normal_map_clear(void);
static s32 normal_command_count(void);
static const char *normal_command(s32 i, const char **desc);

#endif
