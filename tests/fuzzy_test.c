// The minibuffer's fuzzy matching, and the text it and the bar draw (text_is_control).

#include "../src/rextty.c"
#include "frontend_none.c"

static s32 failures;

#define CHECK(what, cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            printf("FAIL %s\n", what);                                                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void matches(const char *text, const char *query, const char *want_pos)
{
    s32 pos[32];
    s32 s = fuzzy_score(text, query, pos, 32);
    char what[160], got[96] = "";
    snprintf(what, sizeof what, "'%s' matches '%s'", query, text);
    CHECK(what, s >= 0);
    if (s < 0 || !want_pos)
    {
        return;
    }
    for (s32 i = 0; i < 32 && pos[i] >= 0; i++)
    {
        snprintf(got + strlen(got), sizeof got - strlen(got), "%s%d", i ? "," : "", pos[i]);
    }
    if (strcmp(got, want_pos))
    {
        printf("FAIL '%s' in '%s': positions %s, want %s\n", query, text, got, want_pos);
        failures++;
    }
}

static void no_match(const char *text, const char *query)
{
    char what[160];
    snprintf(what, sizeof what, "'%s' doesn't match '%s'", query, text);
    CHECK(what, fuzzy_score(text, query, NULL, 0) < 0);
}

static void better(const char *a, const char *b, const char *query)
{
    char what[160];
    snprintf(what, sizeof what, "'%s': '%s' ranks above '%s'", query, a, b);
    CHECK(what, fuzzy_score(a, query, NULL, 0) > fuzzy_score(b, query, NULL, 0));
}

s32 main(void)
{
    matches("beta", "be", "0,1");
    matches("anything", "", "");
    matches("Split Pane Right", "spr", "0,6,11");
    matches("cal_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxs", "ls", NULL); // (far apart: still a match, scored last)
    matches("abcdefghijklmnopqrstuvwxyz0123456789Q", "bQ", NULL);
    // text from elsewhere: a control, or a byte that isn't UTF-8 (the host would run the ESC after it), never passes
    CHECK("\\e is a control", text_is_control("\x1b"));
    CHECK("C1 is a control", text_is_control("\xc2\x9b"));
    CHECK("a lead byte then ESC", text_is_control("\xc2\x1b"));
    CHECK("a lone continuation byte", text_is_control("\x9b"));
    CHECK("a 3-byte lead then ESC", text_is_control("\xe2\x1b]"));
    CHECK("an overlong ESC", text_is_control("\xe0\x80\x9b"));
    CHECK("a surrogate", text_is_control("\xed\xa0\x80"));
    CHECK("past U+10FFFF", text_is_control("\xf4\x90\x80\x80"));
    CHECK("🐍 passes", !text_is_control("\xf0\x9f\x90\x8d"));
    CHECK("é passes", !text_is_control("\xc3\xa9"));
    CHECK("❯ passes", !text_is_control("\xe2\x9d\xaf"));
    {
        char text[] = "ok\xc2\x1b]52;c;x\a!";
        text_drop_controls(text);
        CHECK("text_drop_controls", !strcmp(text, "ok??]52;c;x?!"));
    }
    matches("split pane right", "right split", NULL); // (terms in any order)
    matches("Split Pane", "split", "0,1,2,3,4");      // (lower case ignores case)
    no_match("split pane", "Split");                  // (a capital makes it exact)
    no_match("alpha", "z");
    no_match("split pane", "split zoom"); // (every term must match)
    no_match("ab", "abc");
    // the shortest stretch: "ab" in "a_xab" is the second a
    matches("a_xab", "ab", "3,4");
    better("pane.split", "pane.spxlxixt", "split"); // consecutive letters
    better("Split Pane", "unsplit pane", "split");  // the start of a word
    better("new-session", "nxexw", "new");          // fewer gaps
    better("FooBar", "foobar", "fb");               // camelCase
    // NULL pos with a match
    CHECK("NULL pos", fuzzy_score("rextty", "rx", NULL, 0) >= 0);
    // pos holds at most maxpos entries, the last of them the -1 that ends it
    s32 pos[8] = {-7, -7, -7, -7, -7, -7, -7, -7};
    CHECK("maxpos", fuzzy_score("abcdef", "abcdef", pos, 3) >= 0 && pos[0] == 0 && pos[1] == 1 && pos[2] == -1);
    CHECK("terms sorted", fuzzy_score("ab", "b a", pos, 8) >= 0 && pos[0] == 0 && pos[1] == 1 && pos[2] == -1);
    if (failures)
    {
        return 1;
    }
    printf("fuzzy: all passed\n");
    return 0;
}
