// Marks and the jump list, as Neovim's (mark.c): a place in a pane's text, kept on its text while the pane is here
// and found again by it after (the file says how).
#ifndef REXTTY_SESSION_MARKS_H
#define REXTTY_SESSION_MARKS_H

#define MARK_LINE_BYTES 80 // (of a place's line kept to find it again: enough to tell lines apart)
#define JUMP_MAX 100       // (Neovim's)

// a place in a pane's text, or the pane only
typedef struct
{
    char session_id[96], block_id[96];
    GhosttyTrackedGridRef ref;  // while its pane is here: where it is (NULL: not tracked)
    bool has_point;             // false: the pane only (left in TERMINAL mode)
    s32 x, rows_from_end;       // when its pane isn't here: the column, and the rows above the end of its text
    char line[MARK_LINE_BYTES]; // the start of its line's text (when its pane isn't here)
} MarkPlace;

// a mark: a pane's own (a-z, and " < > [ ]) or a global one (A-Z: a pane in any session)
typedef struct
{
    char name;
    bool changed; // set, moved or deleted since the file was read: written to it (a-z and A-Z)
    bool deleted; // (going: mark_drop_deleted)
    MarkPlace place;
} Mark;

// what a mark is, for the cursor in a pane
typedef enum
{
    MARK_UNSET,     // no such mark
    MARK_HERE,      // in the pane: where
    MARK_ELSEWHERE, // in another pane
} MarkWhere;

// a mark or a jump as the lists show it
typedef struct
{
    char name; // (a mark's)
    char session_id[96], block_id[96];
    s32 line, x; // line: 1 at the top of its pane's text; 0 when its pane isn't here
    char text[MARK_LINE_BYTES];
} MarkInfo;

// a pane goes (closed, or its session left): its places keep their line by its text
static void mark_pane_gone(Pane *pane);
// mark name at a cell of a pane (m's, and NORMAL mode's own: " < > [ ]); -1 and fail if it can't be one
static s32 mark_set_at(u32 name, Pane *pane, Point at);
// m{name}: the mark at NORMAL mode's cursor; -1 and fail
static s32 mark_set(u32 name);
// where mark name is for NORMAL mode's cursor (' and `: where the last jump came from)
static MarkWhere mark_where(u32 name, Point *at);
// a jump waiting for its pane (another session's): taken there when its text has come; when to look again (0: no need)
static f64 jump_tick(void);
// ' and ` to a mark in another pane: go there; -1 and fail
static s32 mark_go(u32 name, bool first_char);
// A jump starts from NORMAL mode's cursor (G, *, a mark): where it is goes on the jump list, and is ''.
static void jump_store_here(void);
// the same, from another place of NORMAL mode's pane (where a search began)
static void jump_store_at(Point at);
// focus left a pane (another pane, tab or session): it goes on the jump list, with NORMAL mode's cursor if it was there
static void jump_focus_left(const char *block_id);
// <C-o> (count places back) and <C-i> (forward); -1 and fail
static s32 jump_back(s32 count);
static s32 jump_forward(s32 count);
// the marks of a pane (block_id; NULL: of every pane) and the global ones, in :marks' order, into *items (in arena)
static s32 mark_list(Arena *arena, const char *block_id, MarkInfo **items);
// the jump list, oldest first, and the place shown (count: past the newest)
static s32 jump_list(Arena *arena, MarkInfo **items, s32 *current);
// true if the mark was set (a-z and " < > [ ]: block_id's)
static bool mark_delete(u32 name, const char *block_id);
// a session opened, with these blocks (Rex's list): the marks of a run before on buffers it no longer has go
static void mark_session_blocks(const char *session_id, const Json *blocks);
static s32 command_marks(Args *a);
static s32 command_markdelete(Args *a);
static s32 command_jumps(Args *a);
static s32 command_jumpclear(Args *a);
// the marks a-z and A-Z written for the next start; everything freed
static void mark_free(void);

#endif
