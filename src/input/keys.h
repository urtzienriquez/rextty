// Keys: decoding what the host terminal sends (legacy bytes or the kitty
// keyboard protocol), and Neovim-style key notation ("<C-M-h>", "<M-H>").
#ifndef REXTTY_KEYS_H
#define REXTTY_KEYS_H

enum
{
    MOD_SHIFT = 1,
    MOD_ALT = 2,
    MOD_CTRL = 4,
    MOD_SUPER = 8
};

// keys that aren't characters (beyond Unicode)
enum
{
    KEY_UP = 0x110000,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PAGEUP,
    KEY_PAGEDOWN,
    KEY_INSERT,
    KEY_DELETE,
    KEY_F1, // ... KEY_F1 + 11 is F12
    KEY_ENTER = 13,
    KEY_TAB = 9,
    KEY_ESC = 27,
    KEY_BACKSPACE = 127,
    KEY_SPACE = 32,
};

typedef struct
{
    s32 cp; // a lowercase letter (shift is in mods), another character, or KEY_*; -1 unknown
    s32 mods;
} Key;

typedef enum
{
    IN_KEY,        // a key (maybe one we can't name: cp -1)
    IN_RELEASE,    // a kitty key release
    IN_MOUSE,      // an SGR mouse event
    IN_PASTE,      // the start of a bracketed paste
    IN_OTHER,      // some other sequence (focus events, replies): pass it on
    IN_INCOMPLETE, // a sequence cut off at the end of the buffer
} InputKind;

typedef struct
{
    s32 button; // SGR button code: 0-2 buttons, +32 motion, 64/65 wheel, 66/67 sideways; modifiers +4/8/16
    s32 x, y;   // 0-based cells
    bool release;
    bool no_forward; // focus and the like, but keep it from the pane (the window selects text)
} Mouse;

static inline bool key_eq(Key a, Key b)
{
    return a.cp == b.cp && a.mods == b.mods;
}

static inline bool keys_equal(const Key *a, const Key *b, s32 count)
{
    for (s32 i = 0; i < count; i++)
    {
        if (!key_eq(a[i], b[i]))
        {
            return false;
        }
    }
    return true;
}

// decode one input event at p; its length (always >= 1 unless IN_INCOMPLETE)
static inline u64 key_next(const u8 *p, u64 n, InputKind *kind, Key *key, Mouse *mouse);
// false if malformed
static bool key_parse(const char *s, Key *out);
// back to notation
static void key_name(Key k, char *buf, u64 n);
// a key as a program that didn't ask for the kitty protocol reads it (ctrl+c ->
// 0x03, alt+x -> ESC x); 0 for keys whose legacy form isn't this simple
static inline u64 key_legacy(Key k, u8 *out, u64 cap);

#endif
