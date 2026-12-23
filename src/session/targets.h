// What the rest of rextty uses from targets.c (the file says what it does).
#ifndef REXTTY_SESSION_TARGETS_H
#define REXTTY_SESSION_TARGETS_H

// when a buffer last had the focus (greater: later)
typedef struct
{
    char block_id[96];
    u64 order;
} UsedBuffer;

// a pane as the lists of every pane name it: where it is, and its names
typedef struct
{
    char block_id[96];
    s32 number; // Pane.number; 0 in a session not shown
    char session_id[96];
    char session_name[128];
    char tab_id[96];
    char tab_name[160];
    bool tab_named;  // tab_name is one you gave it, not what its focused window shows
    s32 tab_index;   // counted from tab_base_index
    bool tab_active; // the tab its session shows
    char label[128]; // Rex's label, the made-up ones too ("shell"): what a target can name
    char name[128];  // its own name (:bufferrename), "" while Rex's made-up one
    bool floating;
    bool hidden; // in no tab (tab_id "", tab_index 0)
} PaneInfo;

// a pane's id as Rex's lists show it: the end of the id
static const char *target_short_id(const char *block_id);
// whether a target names the thing with this id and label: the id itself, its end (4 characters or more), or the
// label
static bool target_matches(const char *target, const char *id, const char *label);
// the panes of a session, or (NULL) of every one, that on screen first, in the arena; -1 with an error. That on
// screen's are known here: only the others' are asked for.
static s32 target_pane_list(Arena *arena, const char *session_id, PaneInfo **out);
// a buffer has the focus now
static void target_note_used(const char *block_id);
// when a buffer last had the focus: greater, later (0: not since rextty attached)
static u64 target_used_order(const char *block_id);
// the buffer of this session focused before the current one, Neovim's alternate buffer ("": none since rextty attached)
static const char *target_previous_buffer(void);
// the pane a target names: 0 with it in out, or -1 with an error
static s32 target_pane(const char *target, PaneInfo *out);
// where a buffer is, for a list: "tab 2", "tab 3 (build)" when you named it, or "hidden"
static void target_place(const PaneInfo *info, char *out, u64 size);
// the session a target names (0, a name, an id or its end): 0 with its id, or -1 with an error
static s32 target_session(const char *target, char *session_id, u64 size);

#endif
