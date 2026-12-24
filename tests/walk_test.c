// i a I A in a program's text box (modes/normal_walk.c): which places on the screen the program's cursor may be sent
// to, and how many arrows away they are.

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect(const char *what, s64 got, s64 want)
{
    if (got != want)
    {
        printf("FAIL %s: %" PRId64 ", want %" PRId64 "\n", what, got, want);
        failures++;
    }
}

// the screen a program drew, as NORMAL mode reads it
static void screen(Pane *pane, const char *text)
{
    if (pane->term)
    {
        ghostty_terminal_free(pane->term);
    }
    if (ghostty_terminal_new(NULL, &pane->term, 60, 12) != GHOSTTY_SUCCESS)
    {
        die("no terminal");
    }
    ghostty_terminal_vt_write(pane->term, (const u8 *)text, strlen(text));
    normal_pane = pane, normal_term = pane->term;
    normal_width = 60, normal_rows = 12, view_off = 0, view_len = 12;
    normal_row_text.valid = false;
}

#define RULE "────────────────────────────────────────\r\n"

s32 main(void)
{
    setlocale(LC_CTYPE, "C.UTF-8");
    Pane pane = {0};

    // Claude Code's: rules above and under it, the rows after the first indented
    screen(&pane, "said before\r\n" RULE "❯ hello brave\r\n  second\r\n" RULE "  status");
    expect("text's end", normal_walk_text_end(2, 40), 13);
    expect("back on a row", normal_walk_distance((Point){8, 2}, (Point){13, 2}), 5);
    expect("to the row above", normal_walk_distance((Point){8, 2}, (Point){8, 3}), 5 + 1 + 6);
    expect("reach its first row", normal_walk_can_reach((Point){8, 3}, (Point){8, 2}), true);
    expect("reach what was said", normal_walk_can_reach((Point){8, 3}, (Point){2, 0}), false);
    expect("reach the status", normal_walk_can_reach((Point){8, 3}, (Point){4, 5}), false);
    screen(&pane, RULE "❯ \r\n" RULE);
    expect("left in an empty box", normal_walk_can_reach((Point){2, 1}, (Point){0, 1}), false);

    // opencode's: a border at the left, a sidebar at the right
    screen(&pane, "  said\r\n  ┃  one two          sidebar\r\n  ┃  日本 x\r\n");
    expect("text before a sidebar", normal_walk_text_end(1, 5), 12);
    expect("text's start after the border", normal_walk_text_start(1), 5);
    expect("wide characters", normal_walk_distance((Point){5, 2}, (Point){11, 2}), 4);
    expect("reach in the border", normal_walk_can_reach((Point){11, 2}, (Point){6, 1}), true);
    expect("reach outside the border", normal_walk_can_reach((Point){11, 2}, (Point){3, 0}), false);

    screen(&pane, "  said\r\n  ┃\r\n  ┃  one\r\n  ┃\r\n  ┃  two");
    expect("a box's padding", normal_walk_can_reach((Point){7, 4}, (Point){5, 1}), false);
    expect("an empty line in a box", normal_walk_can_reach((Point){7, 4}, (Point){5, 3}), true);

    // a box's right border isn't text
    screen(&pane, "╭──────────────╮\r\n│ > hello      │\r\n╰──────────────╯");
    expect("text before a right border", normal_box_has_text_after((Point){6, 1}), true);
    expect("only a right border", normal_box_has_text_after((Point){9, 1}), false);

    // a suggestion after what is typed isn't taken
    screen(&pane, "> ab\x1b[2mcd\x1b[0m \x1b[90mef\x1b[0m");
    expect("typed", normal_walk_is_suggestion((Point){3, 0}), false);
    expect("faint", normal_walk_is_suggestion((Point){4, 0}), true);
    expect("grey", normal_walk_is_suggestion((Point){7, 0}), true);

    // what needs no counting: a character a cell, after other text
    screen(&pane, "> one two [Image #1] x  y");
    expect("plain", normal_box_is_plain((Point){6, 0}, (Point){9, 0}), true);
    expect("at the text's start", normal_box_is_plain((Point){2, 0}, (Point){5, 0}), false);
    expect("a picture's name", normal_box_is_plain((Point){6, 0}, (Point){12, 0}), false);
    expect("after a picture's name", normal_box_is_plain((Point){21, 0}, (Point){22, 0}), true);

    // a line the program wrapped is one line, joined by a space; a short one ended there
    static char text[256];
    screen(&pane, "> one two three four five six seven eight nine ten eleven\r\n  twelve\r\n  end");
    expect("characters", normal_box_read((Point){2, 0}, (Point){5, 2}, false, text, sizeof text), 66);
    expect("lines", strcmp(text, "one two three four five six seven eight nine ten eleven twelve\nend"), 0);
    expect("indent", normal_box_indent("  ┃  one\n  ┃    two", strlen("  ┃  one\n  ┃    two")), 5);

    // without a border: what is above a prompt's row isn't in its text, and what goes on under it is
    screen(&pane, "output here\r\nmore\r\n% ls one");
    expect("a prompt's row", normal_walk_can_reach((Point){8, 2}, (Point){3, 2}), true);
    expect("output above a prompt", normal_walk_can_reach((Point){8, 2}, (Point){1, 1}), false);
    screen(&pane, "old\r\n>>> for i in x:\r\n...     go");
    expect("Python's first line", normal_walk_can_reach((Point){10, 2}, (Point){6, 1}), true);
    expect("above Python's", normal_walk_can_reach((Point){10, 2}, (Point){1, 0}), false);
    screen(&pane, "said\r\n› one\r\n\r\n  two");
    expect("over an empty line", normal_walk_can_reach((Point){5, 3}, (Point){3, 1}), true);
    expect("above it all", normal_walk_can_reach((Point){5, 3}, (Point){1, 0}), false);
    screen(&pane, "old\r\n% one two three four five six seven eight nine ten eleven twelve thirteen");
    expect("a wrapped line", normal_walk_can_reach((Point){6, 2}, (Point){4, 1}), true);
    expect("above a wrapped line", normal_walk_can_reach((Point){6, 2}, (Point){1, 0}), false);

    // where typing began, told from the row before and after it
    static u32 before[WALK_ROW], now[WALK_ROW];
    screen(&pane, "> one two\r\n> new one two\r\n> one two!\r\n> other two");
    normal_walk_copy_row(0, before);
    normal_walk_copy_row(1, now);
    expect("typed at the start", normal_box_typed_from(before, 5, now, 6), 2);
    normal_walk_copy_row(2, now);
    expect("typed at the end", normal_box_typed_from(before, 5, now, 10), 9);
    normal_walk_copy_row(3, now);
    expect("another text", normal_box_typed_from(before, 5, now, 7), -1);

    // who has a text box: pastes asked for, the cursor shown, no shell's prompt
    screen(&pane, "");
    expect("a pager", normal_walk_has_text_box(), false);
    screen(&pane, "\x1b[?2004h");
    expect("a text box", normal_walk_has_text_box(), true);
    pane.at_prompt = true;
    expect("a shell's prompt", normal_walk_has_text_box(), false);
    pane.at_prompt = false;
    screen(&pane, "\x1b[?2004h\x1b[?25l");
    expect("a menu", normal_walk_has_text_box(), false);
    ghostty_terminal_free(pane.term);
    if (failures)
    {
        printf("walk: %d failures\n", failures);
        return 1;
    }
    printf("walk: all passed\n");
    return 0;
}
