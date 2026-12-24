// Rex key spelling: parsing, normalizing, naming, and client.key events.

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect_same(const char *what, const char *got, const char *want)
{
    if (strcmp(got, want))
    {
        printf("FAIL %s: got '%s', want '%s'\n", what, got, want);
        failures++;
    }
}

static void spell(const char *in, const char *want)
{ // any notation -> Rex spelling
    char buf[64] = "(unreadable)";
    if (!key_spelling_from_any(in, buf, sizeof buf))
    {
        snprintf(buf, sizeof buf, "(unreadable)");
    }
    expect_same(in, buf, want);
}

static void event(Key k, const char *want)
{
    Buffer b = {0};
    key_spelling_event_json(&b, k, "press");
    expect_same("event", (char *)b.p, want);
    buffer_free(&b);
}

s32 main(void)
{
    spell("ctrl+b", "ctrl+b");
    spell("?", "shift+/");
    spell("<C-?>", "ctrl+shift+/");
    spell("<C-\xc3\xa9>", "ctrl+\xc3\xa9"); // (a mapping's: Rex never hears of it)
    {                                       // a key with no name is refused, not bound to "?" (shift+/)
        char buf[64];
        if (key_spelling_from_any("\x01", buf, sizeof buf))
        {
            printf("FAIL: an unnamed key was spelled '%s'\n", buf);
            failures++;
        }
        clear_error();
    }
    spell("control+B", "ctrl+b");
    spell("alt+H", "alt+h"); // as Rex reads it
    spell("alt+shift+h", "alt+shift+h");
    spell("shift+ctrl+alt+x", "ctrl+alt+shift+x");
    spell("<M-H>", "alt+shift+h"); // Neovim notation
    spell("<C-M-h>", "ctrl+alt+h");
    spell("<C-b>", "ctrl+b");
    spell("%", "shift+5");
    spell("\"", "shift+'");
    spell(":", "shift+;");
    spell("[", "["); // (not the start of a physical key)
    spell("ctrl+b>[", "(unreadable)");
    spell("K", "shift+k");
    spell("x", "x");
    spell("<CR>", "enter");
    spell("<Space>", "space");
    spell("<Left>", "left");
    spell("<F12>", "f12");
    spell("escape", "esc");
    spell("page_up", "pageup");
    spell("arrow_left", "left");
    spell("cmd+[KeyK]", "cmd+k");
    spell("ctrl+[Digit5]", "ctrl+5");
    spell("ctrl+]", "ctrl+]");
    spell("comma", "(unreadable)");
    spell("hyper+x", "(unreadable)");

    // keys as the terminal sends them match the bindings' spelling
    Key a, b;
    key_spelling_parse("shift+5", &a);
    b = key_spelling_normalize((Key){'%', 0});
    if (!key_eq(a, b))
    {
        printf("FAIL %% is shift+5\n"), failures++;
    }

    event((Key){'b', MOD_CTRL},
          "{\"key\":\"key_b\",\"mods\":\"ctrl\",\"consumed_mods\":\"\",\"text\":\"\",\"unshifted_codepoint\":98,"
          "\"composing\":false,\"action\":\"press\"}");
    event(
        (Key){'%', 0},
        "{\"key\":\"digit_5\",\"mods\":\"shift\",\"consumed_mods\":\"shift\",\"text\":\"%\",\"unshifted_codepoint\":53,"
        "\"composing\":false,\"action\":\"press\"}");
    event(
        (Key){KEY_LEFT, MOD_ALT | MOD_SHIFT},
        "{\"key\":\"arrow_left\",\"mods\":\"shift+alt\",\"consumed_mods\":\"\",\"text\":\"\",\"unshifted_codepoint\":0,"
        "\"composing\":false,\"action\":\"press\"}");
    event((Key){'g', 0},
          "{\"key\":\"key_g\",\"mods\":\"\",\"consumed_mods\":\"\",\"text\":\"g\",\"unshifted_codepoint\":103,"
          "\"composing\":false,\"action\":\"press\"}");

    { // and back, to show them
        Key k = key_spelling_denormalize(key_spelling_normalize((Key){'%', 0}));
        if (k.cp != '%' || k.mods)
        {
            printf("FAIL denorm %%\n"), failures++;
        }
        k = key_spelling_denormalize(key_spelling_normalize((Key){'G', 0}));
        if (k.cp != 'G' || k.mods)
        {
            printf("FAIL denorm G\n"), failures++;
        }
        k = key_spelling_denormalize((Key){'w', MOD_CTRL});
        if (k.cp != 'w' || k.mods != MOD_CTRL)
        {
            printf("FAIL denorm ctrl+w\n"), failures++;
        }
    }
    if (failures)
    {
        printf("rexkey: %d failed\n", failures);
        return 1;
    }
    printf("rexkey: all passed\n");
    return 0;
}
