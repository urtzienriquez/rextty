// The window's key encoding: XKB keycodes and modifiers -> bytes for the pane.

#include "../src/rextty.c"
#include "frontend_none.c"

#include "../src/apps/gui/keycodes.h"
#include "../src/apps/gui/keyenc.h"
#include "../src/apps/gui/keyenc.c"

static s32 fails;

static void show(const u8 *s, u64 n, char *out, u64 cap)
{
    u64 o = 0;
    for (u64 i = 0; i < n && o + 5 < cap; i++)
    {
        o += (u64)snprintf(out + o, cap - o, s[i] < 0x20 || s[i] >= 0x7f ? "\\x%02x" : "%c", s[i]);
    }
    out[o] = 0;
}

static void expect(KeyEncoder *k, GhosttyTerminal t, const char *what, KeyInput in, const char *want, u64 wantn)
{
    u8 out[64];
    u64 n = keyenc_encode(k, t, &in, out, sizeof out);
    if (n != wantn || memcmp(out, want, n))
    {
        char got[256], exp[256];
        show(out, n, got, sizeof got);
        show((const u8 *)want, wantn, exp, sizeof exp);
        printf("FAIL %s: got \"%s\", want \"%s\"\n", what, got, exp);
        fails++;
    }
}

#define PRESS GHOSTTY_KEY_ACTION_PRESS
#define EXPECT(what, in, want) expect(&k, t, what, in, want, sizeof(want) - 1)

s32 main(void)
{
    // XKB keycodes (evdev + 8): a 38, c 54, h 43, Return 36, Left 113, Escape 9, F1 67
    KeyEncoder k;
    GhosttyTerminal t = NULL;
    if (keyenc_init(&k) || ghostty_terminal_new(NULL, &t, 80, 24) != GHOSTTY_SUCCESS)
    {
        printf("setup failed\n");
        return 1;
    }
    if (keyenc_key(38) != GHOSTTY_KEY_A || keyenc_key(113) != GHOSTTY_KEY_ARROW_LEFT || keyenc_key(9999))
    {
        printf("FAIL keycode table\n"), fails++;
    }
    EXPECT("a", ((KeyInput){38, PRESS, 0, 0, "a", 'a'}), "a");
    EXPECT("shift+a", ((KeyInput){38, PRESS, GHOSTTY_MODS_SHIFT, GHOSTTY_MODS_SHIFT, "A", 'a'}), "A");
    EXPECT("ctrl+c", ((KeyInput){54, PRESS, GHOSTTY_MODS_CTRL, 0, "", 'c'}), "\x03");
    EXPECT("alt+h", ((KeyInput){43, PRESS, GHOSTTY_MODS_ALT, 0, "h", 'h'}), "\x1bh");
    EXPECT("enter", ((KeyInput){36, PRESS, 0, 0, "", 0}), "\r");
    EXPECT("escape", ((KeyInput){9, PRESS, 0, 0, "", 0}), "\x1b");
    EXPECT("left", ((KeyInput){113, PRESS, 0, 0, "", 0}), "\x1b[D");
    EXPECT("ctrl+left", ((KeyInput){113, PRESS, GHOSTTY_MODS_CTRL, 0, "", 0}), "\x1b[1;5D");
    EXPECT("f1", ((KeyInput){67, PRESS, 0, 0, "", 0}), "\x1bOP");
    EXPECT("é (a layout's text)", ((KeyInput){26, PRESS, 0, 0, "é", 0}), "é");
    EXPECT("release (legacy: nothing)", ((KeyInput){38, GHOSTTY_KEY_ACTION_RELEASE, 0, 0, "", 'a'}), "");
    // cursor keys in application mode (DECCKM), as vim and less set them
    ghostty_terminal_vt_write(t, (const u8 *)"\x1b[?1h", 5);
    EXPECT("left (application mode)", ((KeyInput){113, PRESS, 0, 0, "", 0}), "\x1bOD");
    ghostty_terminal_vt_write(t, (const u8 *)"\x1b[?1l", 5);
    // the kitty keyboard protocol (what nvim and others ask for): disambiguate
    ghostty_terminal_vt_write(t, (const u8 *)"\x1b[>1u", 5);
    EXPECT("kitty: ctrl+c", ((KeyInput){54, PRESS, GHOSTTY_MODS_CTRL, 0, "", 'c'}), "\x1b[99;5u");
    EXPECT("kitty: escape", ((KeyInput){9, PRESS, 0, 0, "", 0}), "\x1b[27u");
    EXPECT("kitty: a", ((KeyInput){38, PRESS, 0, 0, "a", 'a'}), "a");
    ghostty_terminal_free(t);
    keyenc_free(&k);
    if (!fails)
    {
        printf("keyenc: all passed\n");
    }
    return fails ? 1 : 0;
}
