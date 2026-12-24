// What the rest of rextty uses from saved_list.c (the file says what it does).
#ifndef REXTTY_SESSION_SAVED_LIST_H
#define REXTTY_SESSION_SAVED_LIST_H

typedef struct
{
    char name[256], desc[300];
    s64 at;
    bool is_open; // (a live session has its name: restoring it switches there; saved_mark_open)
} SavedInfo;

// "rextty sessionrestore": print the saved sessions
static inline s32 saved_print(void);
// the saved sessions, newest first, those whose session is open marked, in the arena: their count
static s32 saved_list_marked(Arena *arena, SavedInfo **out);
// the live session named as the save: its id, or false
static bool saved_open_session(const char *name, char *session_id, u64 session_id_size);
// saved sessions (saved.c)
static s32 command_sessionsave(Args *a);
static s32 command_sessionrestore(Args *a);
static s32 command_sessiondelete(Args *a);

#endif
