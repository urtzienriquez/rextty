// What the rest of rextty uses from saved_list.c (the file says what it does).
#ifndef REXTTY_SESSION_SAVED_LIST_H
#define REXTTY_SESSION_SAVED_LIST_H

typedef struct
{
    char name[256];
    s64 at;
    char when[24], size[48], programs[160]; // "2026-12-25 00:32", "2 tabs, 4 buffers", "nvim bash"
    bool is_open; // (a live session has its name: restoring it switches there; saved_mark_open)
} SavedInfo;

// "rextty sessionrestore": print the saved sessions
static inline s32 saved_print(void);
// the saved sessions, newest first, those whose session is open marked, in the arena: their count
static s32 saved_list_marked(Arena *arena, SavedInfo **out);
// what completion and the shell say of one: when, its size, its programs, and if it is open
static const char *saved_describe(const SavedInfo *save, char *text, u64 text_size);
// the live session named as the save: its id, or false
static bool saved_open_session(const char *name, char *session_id, u64 session_id_size);
// saved sessions (saved.c)
static s32 command_sessionsave(Args *a);
static s32 command_sessionrestore(Args *a);
static s32 command_sessiondelete(Args *a);

#endif
