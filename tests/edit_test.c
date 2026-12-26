// gf's names of files in text (commands/edit.c), a command's output as a text object, and a search with a capital.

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

// the file text names at the first '^' (left out)
static void expect_file(const char *text, const char *path, s32 line, s32 column)
{
    char without[300];
    const char *mark = strchr(text, '^');
    snprintf(without, sizeof without, "%.*s%s", (s32)(mark - text), text, mark + 1);
    FilePlace place;
    if (!file_place_in(without, (u64)(mark - text), &place))
    {
        place.path[0] = 0;
    }
    if (strcmp(place.path, path) || place.line != line || place.column != column)
    {
        printf("FAIL %s: \"%s\" %d %d\n", text, place.path, place.line, place.column);
        failures++;
    }
}

static void screen(Pane *pane, const char *text)
{
    if (pane->term)
    {
        ghostty_terminal_free(pane->term);
    }
    if (ghostty_terminal_new(NULL, &pane->term, 20, 24) != GHOSTTY_SUCCESS)
    {
        die("no terminal");
    }
    ghostty_terminal_vt_write(pane->term, (const u8 *)text, strlen(text));
    normal_pane = pane, normal_term = pane->term;
    normal_width = 20, normal_rows = 24, view_off = 0, view_len = 24;
    normal_row_text.valid = false;
}

// the rows of the object at row y, as first * 100 + last (-1: none)
static s32 output_rows(NormalCommandId object, s32 y)
{
    Point a, b;
    bool linewise;
    return normal_object(object, (Point){0, y}, &a, &b, &linewise) ? a.y * 100 + b.y : -1;
}

static s32 matches(const char *needle)
{
    normal_search_begin(needle, normal_has_capital(needle));
    normal_search_continue(INFINITY);
    return normal_state.match_count;
}

#define PROMPT "\x1b]133;A\x07$ \x1b]133;B\x07"
#define RUN "\r\n\x1b]133;C\x07"
#define DONE "\x1b]133;D;0\x07"

s32 main(void)
{
    setlocale(LC_CTYPE, "C.UTF-8");
    expect_file("at src/ma^in.c:42:7: error", "src/main.c", 42, 7);
    expect_file("src/main.c:4^2", "src/main.c", 42, 0);
    expect_file("src/main.c:42:int ma^in(void)", "main", 0, 0);
    expect_file("^src/main.c:42:int main(void)", "src/main.c", 42, 0);
    expect_file("ma^in.c(42): error", "main.c", 42, 0);
    expect_file("main.c^(42,7): error", "main.c", 42, 7);
    expect_file("  File \"/a/m^ain.py\", line 12, in f", "/a/main.py", 12, 0);
    expect_file("See `doc/k^eys.txt`.", "doc/keys.txt", 0, 0);
    expect_file("in ~/no^tes.md, then", "~/notes.md", 0, 0);
    expect_file("modified: ^  src/a.c", "src/a.c", 0, 0);
    expect_file("wait for it^...", "it", 0, 0);
    expect_file("a.c:99999999999^9", "a.c", 1 << 24, 0);
    expect_file("nothing   ^  ", "", 0, 0);
    expect_file("::^:12", "::", 12, 0);
    expect_file("日本/ファ^イル.c:3", "日本/ファイル.c", 3, 0);

    // names with blanks and brackets, where there is such a file
    char directory[] = "/tmp/rextty-edit-XXXXXX", name[200];
    if (!mkdtemp(directory))
    {
        die("no folder");
    }
    static const char *const names[] = {"my report (1).docx", "report", "a b.c"};
    for (u64 i = 0; i < array_count(names); i++)
    {
        snprintf(name, sizeof name, "%s/%s", directory, names[i]);
        FILE *file = fopen(name, "w");
        file ? fclose(file) : 0;
    }
    FilePlace place = {0};
    const char *line = "-rw 9 my report (1).docx, 'a b.c:12' report";
    for (u64 at = 6; at < 24; at++)
    {
        expect("a long name", file_find_long(directory, line, at, &place) && !strcmp(place.path, names[0]), true);
    }
    expect("a long name's line", file_find_long(directory, line, 28, &place) && place.line == 12, true);
    expect("not a long one", file_find_long(directory, line, strlen(line) - 2, &place), false);
    expect("nor past the end", file_find_long(directory, "", 0, &place), false);
    for (u64 i = 0; i < array_count(names); i++)
    {
        snprintf(name, sizeof name, "%s/%s", directory, names[i]);
        unlink(name);
    }
    rmdir(directory);

    Buffer program = {0};
    file_editor_command(&program, &(FilePlace){.path = "it's; rm -rf x", .line = 3});
    expect("quoted", strstr((char *)program.p, "+3\n$e \"$@\" ./'it'\\''s; rm -rf x'") != NULL, true);
    buffer_clear(&program);
    file_editor_command(&program, &(FilePlace){.path = "-c"});
    expect("no option", strstr((char *)program.p, " ./-c") != NULL, true);
    buffer_free(&program);

    Pane pane = {0};
    // rows: 0 the first command, 1-3 its output, 4 empty; 5 one that prints nothing; 6-7 one of two lines, 8-9 its
    // output; 10 the prompt that waits
    screen(&pane, PROMPT "make" RUN "one\r\n\r\nthree\r\n\r\n" DONE PROMPT "true" RUN DONE PROMPT "for\r\n"
                         "done" RUN "a line that is longer than it\r\n" DONE PROMPT);
    expect("from its prompt", output_rows(O_INNER_OUTPUT, 0), 103);
    expect("from inside", output_rows(O_INNER_OUTPUT, 2), 103);
    expect("with the command", output_rows(O_AN_OUTPUT, 3), 3);
    expect("no output", output_rows(O_INNER_OUTPUT, 5), -1);
    expect("no output, the command", output_rows(O_AN_OUTPUT, 5), 505);
    expect("two lines", output_rows(O_INNER_OUTPUT, 7), 809);
    expect("two lines, with them", output_rows(O_AN_OUTPUT, 9), 609);
    expect("the prompt that waits", output_rows(O_INNER_OUTPUT, 10), 809);
    screen(&pane, "before\r\n" PROMPT);
    expect("nothing run yet", output_rows(O_INNER_OUTPUT, 1), -1);
    expect("above every prompt", output_rows(O_INNER_OUTPUT, 0), -1);
    screen(&pane, "no marks\r\nat all");
    expect("no marks", output_rows(O_INNER_OUTPUT, 1), -1);

    screen(&pane, "Error error ERROR\r\nan Error 日本Error1\r\n123456789012345678Error wraps");
    expect("small letters", matches("error"), 6);
    expect("a capital", matches("Error"), 4);
    expect("capitals", matches("ERROR"), 1);
    expect("a capital after wide characters", matches("本E"), 1);
    expect("a number too", matches("Error1"), 1);
    expect("none", matches("eRROR"), 0);
    expect("no letters", matches("12"), 2);

    // n's last search: the newest in the history file, so also after a restart
    char state[] = "/tmp/rextty-state-XXXXXX", folder[200];
    if (!mkdtemp(state))
    {
        die("no folder");
    }
    setenv("XDG_STATE_HOME", state, 1);
    normal_matches_clear();
    expect("no search yet", normal_search_again(), false);
    picker_history_note("search", "error");
    picker_history_note("search", "Error");
    expect("the last search again", normal_search_again() && normal_state.match_count == 4, true);
    normal_search_close();
    picker_free_history(), picker_history_loaded = false;
    expect("after a restart", normal_search_again() && normal_state.match_count == 4, true);
    const char *more = "\r\nError";
    ghostty_terminal_vt_write(pane.term, (const u8 *)more, strlen(more));
    normal_matches_clear();
    expect("with the output since", normal_search_again() && normal_state.match_count == 5, true);
    normal_state.cur = (Point){0, 0}, normal_row_text.valid = false;
    normal_search_word(false);
    normal_matches_clear();
    expect("a word's: any case", normal_search_again() && normal_state.match_count == 7, true);
    picker_history_note("search", "nowhere");
    normal_matches_clear();
    expect("not found", normal_search_again(), false);
    static const char *const files[] = {"history", "history.lock", ""};
    for (u64 i = 0; i < array_count(files); i++)
    {
        snprintf(folder, sizeof folder, "%s/rextty/%s", state, files[i]);
        remove(folder);
    }
    remove(state);
    normal_search_close();
    ghostty_terminal_free(pane.term);
    return failures != 0;
}
