// What the rest of rextty uses from sessions.c (the file says what it does).
#ifndef REXTTY_CLIENT_SESSIONS_H
#define REXTTY_CLIENT_SESSIONS_H

typedef struct
{
    char id[96];
    char label[128];
} SessionInfo;

// count, or -1
static s32 session_list(Arena *arena, SessionInfo **out);
// the session's view holds the pane this rextty draws in: true (and fail), and it is left
static bool session_holds_rextty(const char *session_id, const char *label, const Json *view);
static s32 session_find_labeled(const char *name, char *id, u64 n, char *label, u64 ln);
static s32 session_find_id(const char *name, char *id, u64 n);
static s32 session_create(const char *label, char *id, u64 n);
static void session_drop_state(void);
static s32 session_switch(const char *id);
// ours was destroyed: go to another, or quit
static void session_gone(void);
static void session_call(const char *method, const char *extra);
// the same, with a callback for the reply (context: copied, as rex_call_with)
static void session_call_with(const char *method, const char *extra, RexReply reply, const void *context,
                              u64 context_size);

#endif
