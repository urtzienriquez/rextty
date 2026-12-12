// Key decoding and notation: legacy bytes and the kitty keyboard protocol.

#include "../src/rextty.c"
#include "frontend_none.c"

static s32 failures;

static void expect_key(const char *what, const char *bytes, u64 n, InputKind kind, const char *notation)
{
    InputKind k;
    Key key;
    Mouse m;
    u64 used = key_next((const u8 *)bytes, n, &k, &key, &m);
    Key want = {-1, 0};
    if (notation && !key_parse(notation, &want))
    {
        printf("FAIL %s: can't parse %s\n", what, notation);
        failures++;
        return;
    }
    char got[48];
    key_name(key, got, sizeof got);
    if (k != kind || (kind == IN_KEY && !key_eq(key, want)) || (kind != IN_INCOMPLETE && used != n))
    {
        printf("FAIL %s: kind %d (want %d), key %s (want %s), used %zu of %zu\n", what, k, kind, got,
               notation ? notation : "-", used, n);
        failures++;
    }
}

#define K(what, s, kind, note) expect_key(what, s, sizeof(s) - 1, kind, note)

static void expect_name(const char *in, const char *out)
{
    Key k;
    char name[48];
    if (!key_parse(in, &k))
    {
        printf("FAIL parse %s\n", in);
        failures++;
        return;
    }
    key_name(k, name, sizeof name);
    if (strcmp(name, out))
    {
        printf("FAIL name %s -> %s (want %s)\n", in, name, out);
        failures++;
    }
}

s32 main(void)
{
    // legacy
    K("letter", "a", IN_KEY, "a");
    K("shifted letter", "H", IN_KEY, "<S-h>");
    K("ctrl+b", "\x02", IN_KEY, "<C-b>");
    K("enter", "\r", IN_KEY, "<CR>");
    K("tab", "\t", IN_KEY, "<Tab>");
    K("backspace", "\x7f", IN_KEY, "<BS>");
    K("escape alone", "\x1b", IN_KEY, "<Esc>");
    K("alt+x", "\x1bx", IN_KEY, "<M-x>");
    K("alt+shift+h", "\x1bH", IN_KEY, "<M-H>");
    K("ctrl+alt+h", "\x1b\x08", IN_KEY, "<C-M-h>");
    K("ctrl+alt+l", "\x1b\x0c", IN_KEY, "<C-M-l>");
    K("utf-8", "\xc3\xb1", IN_KEY, "ñ");
    K("up", "\x1b[A", IN_KEY, "<Up>");
    K("ctrl+up", "\x1b[1;5A", IN_KEY, "<C-Up>");
    K("app up", "\x1bOA", IN_KEY, "<Up>");
    K("up with num lock", "\x1b[1;129A", IN_KEY, "<Up>");
    K("ctrl+left with caps lock", "\x1b[1;69D", IN_KEY, "<C-Left>");
    K("delete", "\x1b[3~", IN_KEY, "<Del>");
    K("F5", "\x1b[15~", IN_KEY, "<F5>");
    K("shift+tab", "\x1b[Z", IN_KEY, "<S-Tab>");
    // kitty keyboard protocol
    K("kitty ctrl+b", "\x1b[98;5u", IN_KEY, "<C-b>");
    K("kitty ctrl+b release", "\x1b[98;5:3u", IN_RELEASE, NULL);
    K("kitty ctrl+alt+h", "\x1b[104;7u", IN_KEY, "<C-M-h>");
    K("kitty alt+shift+h", "\x1b[104;4u", IN_KEY, "<M-H>");
    K("kitty shift+5 -> %", "\x1b[53:37;2u", IN_KEY, "%");
    K("kitty enter", "\x1b[13u", IN_KEY, "<CR>");
    K("kitty escape", "\x1b[27u", IN_KEY, "<Esc>");
    K("kitty left ctrl alone", "\x1b[57442;5u", IN_OTHER, NULL);
    K("kitty ctrl+up", "\x1b[1;5A", IN_KEY, "<C-Up>");
    // other input
    K("focus in", "\x1b[I", IN_OTHER, NULL);
    K("paste start", "\x1b[200~", IN_PASTE, NULL);
    K("DA reply", "\x1b[?62;22c", IN_OTHER, NULL);
    K("OSC reply", "\x1b]11;rgb:0000/0000/0000\x1b\\", IN_OTHER, NULL);
    K("cut-off CSI", "\x1b[1;5", IN_INCOMPLETE, NULL);
    {
        InputKind k;
        Key key;
        Mouse m;
        key_next((const u8 *)"\x1b[<64;10;5M", 11, &k, &key, &m);
        if (k != IN_MOUSE || m.button != 64 || m.x != 9 || m.y != 4 || m.release)
        {
            printf("FAIL mouse wheel: kind %d button %d at %d,%d\n", k, m.button, m.x, m.y);
            failures++;
        }
        key_next((const u8 *)"\x1b[<0;1;1m", 9, &k, &key, &m);
        if (k != IN_MOUSE || !m.release || m.x != 0)
        {
            printf("FAIL mouse release\n");
            failures++;
        }
    }
    // notation round trips
    expect_name("<C-b>", "<C-b>");
    expect_name("<c-M-H>", "<C-M-H>");
    expect_name("<M-S-h>", "<M-H>");
    expect_name("<Space>", "<Space>");
    expect_name("<lt>", "<");
    expect_name("x", "x");
    expect_name("<F12>", "<F12>");
    expect_name("<C-Left>", "<C-Left>");
    // kitty-form keys back to what a legacy program reads
    {
        static const struct
        {
            const char *in, *out;
        } legacy[] = {
            {"\x1b[27u", "\x1b"},       // escape
            {"\x1b[99;5u", "\x03"},     // ctrl+c
            {"\x1b[91;5u", "\x1b"},     // ctrl+[
            {"\x1b[92;5u", "\x1c"},     // ctrl+backslash
            {"\x1b[120;3u", "\x1bx"},   // alt+x
            {"\x1b[104;4u", "\x1bH"},   // alt+shift+h
            {"\x1b[53:37;4u", "\x1b%"}, // alt+shift+5 with its alternate key
            {"\x1b[13;3u", "\x1b\r"},   // alt+enter
            {"\x1b[127;5u", "\x08"},    // ctrl+backspace
            {"\x1b[32;5u", ""},         // ctrl+space: NUL (checked by length)
        };
        for (u64 i = 0; i < sizeof legacy / sizeof *legacy; i++)
        {
            InputKind k;
            Key key;
            Mouse m;
            u64 len = strlen(legacy[i].in);
            key_next((const u8 *)legacy[i].in, len, &k, &key, &m);
            u8 out[16];
            u64 n = key_legacy(key, out, sizeof out);
            u64 want = strlen(legacy[i].out);
            if (!want)
            {
                want = 1; // (NUL)
            }
            if (k != IN_KEY || n != want || memcmp(out, legacy[i].out, want))
            {
                printf("FAIL legacy form of case %zu: kind %d, %zu bytes\n", i, k, n);
                failures++;
            }
        }
        // ctrl+[ and escape are different keys when the host disambiguates them
        InputKind k;
        Key a, b;
        Mouse m;
        key_next((const u8 *)"\x1b[91;5u", 8, &k, &a, &m);
        key_next((const u8 *)"\x1b[27u", 6, &k, &b, &m);
        Key want;
        key_parse("<C-[>", &want);
        if (key_eq(a, b) || !key_eq(a, want))
        {
            printf("FAIL ctrl+[ vs escape\n"), failures++;
        }
    }
    Key bad;
    if (key_parse("<Q-x>", &bad) || key_parse("", &bad) || key_parse("ab", &bad))
    {
        printf("FAIL: accepted bad notation\n");
        failures++;
    }
    if (failures)
    {
        printf("%d failures\n", failures);
    }
    else
    {
        printf("keys: all passed\n");
    }
    return failures != 0;
}
