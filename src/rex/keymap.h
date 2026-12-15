// What the rest of rextty uses from keymap.c (the file says what it does).
#ifndef REXTTY_REX_KEYMAP_H
#define REXTTY_REX_KEYMAP_H

// a binding of the resolved keymap, for listing
typedef struct
{
    char keys[200]; // "ctrl+b c"
    const char *action, *args, *mode, *source, *desc;
    s32 lua_ref;
    bool ok;
} KeymapInfo;

// a binding as the clue box lists it: its keys (all of them) and what it does
typedef void (*ClueFn)(void *context, const Key *keys, s32 key_count, const char *desc);

// ask the server for the keymap
static void keymap_fetch(void);
static void keymap_on_changed(const char *hash);
static s32 keymap_user_set(const char *mode, const char *lhs, const char *action, const char *args, s32 lua_ref,
                           const char *desc);
static s32 keymap_user_del(const char *mode, const char *lhs);
static void keymap_user_clear(void);
static void keymap_forget_lua_refs(void);
static void keymap_free(void);
static void keymap_mode_enter(const char *name, bool once);
static void keymap_mode_exit(void);
static void keymap_mode_exit_all(void);
// a key press: true if the keymap took it
static bool keymap_key(Key k);
// the same, after a count (NORMAL mode's: 3gt); a binding that runs a command line runs it with the count before it
static bool keymap_key_counted(Key k, s32 count);
// the keys of a sequence that matched nothing (NORMAL mode replays them)
static s32 keymap_take_replay(Key *out, s32 max);
// the clue box: the keys typed so far, and the bindings that continue them
static s32 keymap_pending(Key *keys, s32 max);
static void keymap_each_continuation(ClueFn fn, void *context);
// a waiting sequence or the active mode, else NULL
static const char *keymap_status(char *buf, u64 n);
static bool keymap_waiting(void);
static s32 keymap_count(void);
static bool keymap_get(s32 i, KeymapInfo *out);
static s32 keymap_server_actions(void);
static bool keymap_server_action(s32 i, const char **name, const char **title, const char **kind);

#endif
