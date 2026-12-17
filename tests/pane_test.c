// A pane's data stream: Rex's records are taken out wherever the chunks are cut, the rest reaches the mirror.

#include "../src/rextty.c"
#include "frontend_none.c"

static s32 failures;

// the stream cut once at every byte: the record is applied once, and the text around it is all the terminal gets
static void expect_stream(const char *what, const char *stream, const char *text_before, u64 text_len, s32 exit_code)
{
    u64 n = strlen(stream);
    for (u64 cut = 0; cut <= n; cut++)
    {
        Pane pane = {0};
        pane.nonce = 1234;
        if (ghostty_terminal_new(NULL, &pane.term, 80, 24) != GHOSTTY_SUCCESS)
        {
            printf("FAIL %s: no terminal\n", what);
            failures++;
            return;
        }
        pane_live_write(&pane, (const u8 *)stream, cut);
        pane_live_write(&pane, (const u8 *)stream + cut, n - cut);
        u16 cursor_x = 0;
        ghostty_terminal_get(pane.term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &cursor_x);
        if (pane.exited != (exit_code >= 0) || (exit_code >= 0 && pane.exit_code != exit_code) ||
            cursor_x != text_len || pane.pre.len)
        {
            printf("FAIL %s, cut at %zu: exited %d code %d, cursor %u (want %zu), %zu bytes held (%s)\n", what, cut,
                   pane.exited, pane.exit_code, cursor_x, text_len, pane.pre.len, text_before);
            failures++;
        }
        buffer_free(&pane.pre);
        ghostty_terminal_free(pane.term);
    }
}

// the first characters of row y of the screen
static void row_text(GhosttyTerminal term, s32 y, char *text, s32 size)
{
    GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_ACTIVE, .value = {.coordinate = {.x = 0, .y = (u32)y}}};
    GhosttyGridRef ref = {0};
    s32 i = 0;
    if (ghostty_terminal_grid_ref(term, point, &ref) == GHOSTTY_SUCCESS)
    {
        for (; i < size - 1; i++)
        {
            GhosttyCell cell;
            u32 codepoint = 0;
            ref.x = (u16)i;
            if (ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
            {
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &codepoint);
            }
            text[i] = codepoint >= 32 && codepoint < 127 ? (char)codepoint : ' ';
        }
    }
    text[i] = 0;
}

// rextty's shell integration's marks (OSC 7701), the stream cut once at every byte: "E" in the prompt (the shell takes
// rextty's changes in one step), zsh's command line length and cursor; a new prompt or a command forgets them
static void expect_shell_marks(const char *what, const char *stream, bool edits, bool known, s32 chars, s32 cursor)
{
    u64 n = strlen(stream);
    for (u64 cut = 0; cut <= n; cut++)
    {
        Pane pane = {0};
        pane.nonce = 1234;
        if (ghostty_terminal_new(NULL, &pane.term, 80, 24) != GHOSTTY_SUCCESS)
        {
            printf("FAIL %s: no terminal\n", what);
            failures++;
            return;
        }
        pane_live_write(&pane, (const u8 *)stream, cut);
        pane_live_write(&pane, (const u8 *)stream + cut, n - cut);
        if (pane.shell_edits != edits || pane.line_known != known ||
            (known && (pane.line_chars != chars || pane.line_cursor != cursor)))
        {
            printf("FAIL %s, cut at %" PRIu64 ": edits %d known %d chars %d cursor %d\n", what, cut, pane.shell_edits,
                   pane.line_known, pane.line_chars, pane.line_cursor);
            failures++;
        }
        ghostty_terminal_free(pane.term);
        buffer_free(&pane.pre);
    }
}

// Before a resize at bash's prompt (rextty's marks), the rows from the prompt's line to the bottom are made blank rows
// that don't wrap, with the cursor in the same row (bash's redraw climbs from it by the rows the line took); the
// output above stays. Nothing changes at zsh's prompt (redraw=1: the terminal keeps its rows) or while a command runs.
static void expect_prompt_clear(const char *what, const char *mark, const char *after, bool cleared)
{
    Pane pane = {0};
    pane.nonce = 1234;
    if (ghostty_terminal_new(NULL, &pane.term, 30, 6) != GHOSTTY_SUCCESS)
    {
        printf("FAIL %s: no terminal\n", what);
        failures++;
        return;
    }
    char stream[512];
    s32 length = snprintf(stream, sizeof stream,
                          "OUTPUT ABOVE\r\n1\r\n2\r\n\x1b]133;%s\a\x1b]133;P;k=i\aurtzi@debian:~$ \x1b]133;B\a"
                          "echo the quick brown fox jumps over the lazy dog%s", // (16 + 48 columns: rows 3 to 5)
                          mark, after);
    pane_live_write(&pane, (const u8 *)stream, (u64)length);
    u16 cursor_before = 0, cursor_after = 0;
    ghostty_terminal_get(pane.term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cursor_before);
    pane_prompt_clear_line(&pane, 20);
    ghostty_terminal_get(pane.term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cursor_after);
    const char *want[] = {"OUTPUT ABOVE", "1", "2", "urtzi@debian:~$ echo the quick", " brown fox jumps over the lazy",
                          " dog"};
    for (s32 y = 0; y < 6; y++)
    {
        char text[31];
        row_text(pane.term, y, text, sizeof text);
        for (s32 i = (s32)strlen(text) - 1; i >= 0 && text[i] == ' '; i--)
        {
            text[i] = 0;
        }
        const char *expected = cleared && y >= 3 ? "" : want[y];
        if (strcmp(text, expected) != 0 ||
            (cleared && y >= 3 && pane_row_wraps(pane.term, GHOSTTY_POINT_TAG_ACTIVE, y)))
        {
            printf("FAIL %s: row %d \"%s\" (want \"%s\")\n", what, y, text, expected);
            failures++;
        }
    }
    if (cursor_after != cursor_before)
    {
        printf("FAIL %s: cursor row %u (was %u)\n", what, cursor_after, cursor_before);
        failures++;
    }
    buffer_free(&pane.pre);
    ghostty_terminal_free(pane.term);
}

// The link at a cell, and where it is: an OSC 8 link's run of cells (across a wrapped row), a URL's own cells
// without the full stop after it.
static void expect_link(const char *what, const char *text, s32 x, s32 y, const char *want_url, PaneLinkSpan want)
{
    GhosttyTerminal term = NULL;
    if (ghostty_terminal_new(NULL, &term, 20, 4) != GHOSTTY_SUCCESS)
    {
        printf("FAIL %s: no terminal\n", what);
        failures++;
        return;
    }
    ghostty_terminal_vt_write(term, (const u8 *)text, strlen(text));
    char url[256] = "";
    PaneLinkSpan span = {0};
    bool found = pane_link_find(term, GHOSTTY_POINT_TAG_ACTIVE, x, y, url, sizeof url, &span);
    if (found != (want_url != NULL) ||
        (found && (strcmp(url, want_url) || span.is_osc8 != want.is_osc8 || span.x0 != want.x0 || span.y0 != want.y0 ||
                   span.x1 != want.x1 || span.y1 != want.y1)))
    {
        printf("FAIL %s: \"%s\" %d,%d to %d,%d%s\n", what, url, span.x0, span.y0, span.x1, span.y1,
               span.is_osc8 ? " (osc8)" : "");
        failures++;
    }
    ghostty_terminal_free(term);
}

int main(void)
{
    expect_link("osc 8", "see \x1b]8;;https://e.org/x\x1b\\the docs\x1b]8;;\x1b\\ here", 6, 0, "https://e.org/x",
                (PaneLinkSpan){.is_osc8 = true, .x0 = 4, .y0 = 0, .x1 = 11, .y1 = 0});
    expect_link("osc 8 wrapped", "0123456789012345\x1b]8;;https://e.org/w\x1b\\abcdefgh\x1b]8;;\x1b\\", 2, 1,
                "https://e.org/w", (PaneLinkSpan){.is_osc8 = true, .x0 = 16, .y0 = 0, .x1 = 3, .y1 = 1});
    expect_link("url", "go https://a.io/p. ok", 8, 0, "https://a.io/p", (PaneLinkSpan){.x0 = 3, .y0 = 0, .x1 = 16});
    expect_link("url wrapped", "x https://a.io/long/path", 2, 1, "https://a.io/long/path",
                (PaneLinkSpan){.x0 = 2, .y0 = 0, .x1 = 3, .y1 = 1});
    expect_link("no link", "plain words", 3, 0, NULL, (PaneLinkSpan){0});
    expect_prompt_clear("bash's prompt", "A;redraw=last;cl=line", "", true);
    expect_prompt_clear("zsh's prompt", "A;redraw=1", "", false);
    expect_prompt_clear("a command running", "A;redraw=last;cl=line", "\x1b]133;C\a", false);
    expect_stream("record between text", "hello\x1b_rex1;1234;{\"type\":\"child_exited\",\"exit_code\":7}\x1b\\world",
                  "helloworld", 10, 7);
    expect_stream("record ended by BEL", "ab\x1b_rex1;1234;{\"type\":\"child_exited\",\"exit_code\":3}\acd", "abcd", 4,
                  3);
    expect_stream("hex nonce", "x\x1b_rex1;00000000000004d2;{\"type\":\"child_exited\",\"exit_code\":1}\x1b\\y", "xy",
                  2, 1);
    expect_shell_marks("a prompt that takes changes, then the line",
                       "\x1b]133;A;cl=line\a\x1b]7701;E\a~ \x1b]133;B\a\x1b]7701;12;5\aecho", true, true, 12, 5);
    expect_shell_marks("the line, said again", "\x1b]133;A\a\x1b]7701;3;3\a\x1b]7701;140;0\a", false, true, 140, 0);
    expect_shell_marks("a command forgets them", "\x1b]133;A\a\x1b]7701;E\a\x1b]7701;4;4\a\x1b]133;C\aout", false,
                       false, 0, 0);
    expect_shell_marks("a new prompt forgets them", "\x1b]7701;E\a\x1b]7701;4;4\a\x1b]133;A\a$ ", false, false, 0, 0);
    expect_shell_marks("not well formed", "\x1b]7701;12\a\x1b]7701;x;1\a\x1b]7701;E;\a\x1b]7701;1;2", false, false, 0,
                       0);
    // (another program's record, or a wrong nonce, is the terminal's: an APC it ignores)
    expect_stream("wrong nonce", "a\x1b_rex1;99;{\"type\":\"child_exited\",\"exit_code\":5}\x1b\\b", "ab", 2, -1);
    expect_stream("colors around",
                  "\x1b[31mred\x1b[0m\x1b_rex1;1234;{\"type\":\"child_exited\",\"exit_code\":0}\x1b\\ok", "redok", 5,
                  0);
    expect_stream("no record", "\x1b[1mplain\x1b[0m \x1b_other\x1b\\", "plain ", 6, -1);
    // text from elsewhere (titles, labels) drawn for the host terminal: its controls are drawn, not run
    struct
    {
        const char *text;
        bool control;
    } characters[] = {{"a", false},        {"\x1b", true},      {"\a", true},
                      {"\x7f", true},      {"\xc2\x9b", true},  {"\xc2\x80", true},
                      {"\xc2\xa0", false}, {"\xc3\xa9", false}, {"\xe2\x80\xa2", false}};
    for (u64 i = 0; i < array_count(characters); i++)
    {
        if (text_is_control(characters[i].text) != characters[i].control)
        {
            printf("FAIL text_is_control %" PRIu64 "\n", i);
            failures++;
        }
    }
    if (failures)
    {
        printf("pane: %d failures\n", failures);
        return 1;
    }
    printf("pane: all passed\n");
    return 0;
}
