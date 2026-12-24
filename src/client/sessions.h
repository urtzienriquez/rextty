// What the rest of rextty uses from sessions.c (the file says what it does).
#ifndef REXTTY_CLIENT_SESSIONS_H
#define REXTTY_CLIENT_SESSIONS_H

typedef struct
{
    char id[96];
    char label[128];
} SessionInfo;

// the server's sessions, in *out (in arena): their count, or -1
static s32 session_list(Arena *arena, SessionInfo **out);
// the same over another connection than the client's (a command in a shell has its own)
static s32 session_list_from(Rex *rex, Arena *arena, SessionInfo **out);
// the session's view holds the pane this rextty draws in: true (and fail), and it is left
static bool session_holds_rextty(const char *session_id, const char *label, const Json *view);
// the place of the session with this id, else the first with this name, in a list (-1: none); how many have the name
static s32 session_index(const SessionInfo *sessions, s32 count, const char *name, s32 *same_name_count);
static s32 session_find_labeled(const char *name, char *id, u64 n, char *label, u64 ln);
static s32 session_find_id(const char *name, char *id, u64 n);
static s32 session_find_or_create(const char *name, char *id, u64 n);
static s32 session_create(const char *label, char *id, u64 n);
static void session_drop_state(void);
// Show another session. The one left stays attached with its terminals up to date (app.kept_panes) until a third is
// shown, so that going back is as quick as changing tabs.
static s32 session_switch(const char *id);
// the kept session's panes go (it ended, or the connection did)
static void session_drop_kept(void);
// ours was destroyed: go to another, or quit
static void session_gone(void);
static void session_call(const char *method, const char *extra);
// one with an id ("block_id", "window_id"...), and another (other_id NULL: none)
static void session_call_ids(const char *method, const char *key, const char *id, const char *other_key,
                             const char *other_id);
// {"session_id": ...}, what many methods of one session take
static void session_payload(Buffer *b, const char *session_id);
// the same, with a callback for the reply (context: copied, as rex_call_with)
static s32 session_call_with(const char *method, const char *extra, RexReply reply, const void *context,
                             u64 context_size);

#endif
