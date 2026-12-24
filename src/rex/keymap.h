// What the rest of rextty uses from keymap.c (the file says what it does).
#ifndef REXTTY_REX_KEYMAP_H
#define REXTTY_REX_KEYMAP_H

// where a binding is from: rextty's defaults, the user's init.lua (what it maps, and what it takes away from Rex)
#define KEYMAP_SOURCE_DEFAULTS "rextty"
#define KEYMAP_SOURCE_USER "rextty-init"

enum
{
    KEYMAP_MAX_KEYS = 8 // in one binding or mapping
};

// a binding of the resolved keymap, for listing
typedef struct
{
    char keys[200]; // "ctrl+b c"
    const char *action, *args, *mode, *source, *desc;
    const Key *key_list;
    s32 key_count;
    bool ok;
} KeymapInfo;

// keys that waited for a sequence that didn't come, to be handled as typed now
typedef struct
{
    Key keys[KEYMAP_MAX_KEYS + 1];
    s32 count;
    bool first_plain; // the first one can't start a mapping: it did, and nothing came of it
    bool unmapped;    // they were fed with their built-in meaning (keymap_set_unmapped)
} KeymapReplay;

// a binding as the clue box lists it: its keys (all of them) and what it does
typedef void (*ClueFn)(void *context, const Key *keys, s32 key_count, const char *desc);

// ask the server for the keymap
static void keymap_fetch(void);
static void keymap_on_changed(const char *hash);
// lhs, in any notation ("<leader>aa", "gx", "ctrl+b>c"), as keys (KEYMAP_MAX_KEYS); how many, or -1 and fail
static s32 keymap_parse_keys(const char *lhs, Key *keys);
// take a default or a binding of Rex's away (keymap_fetch after it)
static s32 keymap_remove(const char *mode, const char *lhs);
static void keymap_removals_clear(void);
static void keymap_free(void);
static void keymap_mode_enter(const char *name, bool once);
static void keymap_mode_exit(void);
static void keymap_mode_exit_all(void);
// a key press: true if the keymap took it
static bool keymap_key(Key k);
// the keys that wait are something by themselves, and nothing came after them for 'timeout_ms': it runs. True if so
// (take the replay)
static bool keymap_timeout(f64 now, f64 *wake);
// (after keymap_key or keymap_timeout) the keys to handle again, if any
static KeymapReplay keymap_take_replay(void);
// whether the keys that come next have their built-in meaning, whatever is mapped; set: what it was before
static bool keymap_is_unmapped(void);
static bool keymap_set_unmapped(bool unmapped);
// the clue box: the keys typed so far, and the bindings that continue them
static s32 keymap_pending(Key *keys, s32 max);
static void keymap_each_continuation(ClueFn fn, void *context);
// normalized keys as Neovim writes them: <C-w>v
static void keymap_notation(const Key *keys, s32 count, char *out, u64 size);
// a waiting sequence or the active mode, else NULL
static const char *keymap_status(char *buf, u64 n);
static bool keymap_waiting(void);
static s32 keymap_count(void);
static bool keymap_get(s32 i, KeymapInfo *out);

static bool keymap_same_mode(const char *a, const char *b); // (NULL: every mode)

#endif
