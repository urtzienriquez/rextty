// A key press in the window -> the bytes the program in the pane should get,
// with libghostty-vt's encoder (legacy, xterm modifyOtherKeys, or the kitty
// keyboard protocol, whichever the program asked for). No GTK here, so it can
// be tested on its own.
#ifndef REXTTY_KEYENC_H
#define REXTTY_KEYENC_H

typedef struct
{
    u32 keycode; // XKB keycode (what GDK calls the hardware keycode)
    GhosttyKeyAction action;
    GhosttyMods mods, consumed;
    const char *utf8; // the text the key makes ("" for none)
    u32 unshifted;    // the key's character without modifiers (0: none)
} KeyInput;

typedef struct
{
    GhosttyKeyEncoder enc;
    GhosttyKeyEvent ev;
} KeyEncoder;

// 0 or -1
static s32 keyenc_init(KeyEncoder *k);
static void keyenc_free(KeyEncoder *k);
// GHOSTTY_KEY_UNIDENTIFIED if unknown
static GhosttyKey keyenc_key(u32 keycode);
// encode for terminal t (its modes decide the encoding). Returns the number of
// bytes written to out (0: nothing to send).
static u64 keyenc_encode(KeyEncoder *k, GhosttyTerminal t, const KeyInput *in, u8 *out, u64 cap);

#endif
