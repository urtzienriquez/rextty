// Marks and the jump list: a place keeps to its text while its pane is here, finds its line again after the pane
// went, the jump list keeps a place once and at most JUMP_MAX, and global marks outlast a run (marks.json).

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect(bool ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL %s\n", what);
        failures++;
    }
}

// lines "line 1" ... "line count" written to a terminal
static void write_lines(GhosttyTerminal term, s32 first, s32 count)
{
    char text[32];
    for (s32 i = first; i < first + count; i++)
    {
        s32 size = snprintf(text, sizeof text, "line %d\r\n", i);
        ghostty_terminal_vt_write(term, (const u8 *)text, (u64)size);
    }
}

// the row of the terminal's text that reads text (-1: none)
static s32 row_of(GhosttyTerminal term, const char *text)
{
    return mark_find_line(term, mark_rows(term), 0, text);
}

static void make_pane(Pane *pane, Pane **list, const char *block_id)
{
    *pane = (Pane){0};
    copy_text(pane->block_id, sizeof pane->block_id, block_id);
    copy_text(pane->buffer_id, sizeof pane->buffer_id, block_id);
    ghostty_terminal_new(NULL, &pane->term, 40, 5);
    write_lines(pane->term, 1, 100);
    list[0] = pane;
    app.panes = list, app.pane_count = 1;
}

s32 main(void)
{
    char dir[] = "/tmp/rextty-marks-test-XXXXXX";
    if (!mkdtemp(dir))
    {
        printf("FAIL no folder\n");
        return 1;
    }
    setenv("XDG_DATA_HOME", dir, 1);
    copy_text(app.session_id, sizeof app.session_id, "session:test");
    Pane pane, *list[1];
    make_pane(&pane, list, "block:one");

    // tracked: more output doesn't move a place off its line
    s32 row = row_of(pane.term, "line 50");
    MarkPlace place = mark_place_make(&pane, true, (Point){2, row});
    write_lines(pane.term, 101, 50);
    Point at;
    char text[MARK_LINE_BYTES];
    expect(mark_place_point(&place, &pane, false, &at), "a tracked place has a point");
    mark_row_text(pane.term, at.y, text, sizeof text);
    expect(!strcmp(text, "line 50") && at.x == 2, "a tracked place stays on its line");

    // the pane goes, and comes back with more text: the place finds its line by its text
    mark_place_detach(&place, pane.term);
    expect(!place.ref && !strcmp(place.line, "line 50"), "a place that leaves keeps its line's text");
    ghostty_terminal_free(pane.term);
    ghostty_terminal_new(NULL, &pane.term, 40, 5);
    write_lines(pane.term, 1, 170);
    expect(mark_place_point(&place, &pane, true, &at), "a place finds its line again");
    mark_row_text(pane.term, at.y, text, sizeof text);
    expect(!strcmp(text, "line 50"), "the line it finds is its own");
    mark_place_free(&place);
    MarkPlace missing = {.has_point = true, .line = "line 999"};
    expect(!mark_place_point(&missing, &pane, true, &at), "a line that isn't there isn't found");

    // a pane's stream drops: its terminal goes and another comes, and its marks keep their lines
    Pane *streamed = pane_new("block:streamed", "block:streamed"), *streamed_list[1] = {streamed};
    app.panes = streamed_list;
    ghostty_terminal_new(NULL, &streamed->term, 40, 5);
    write_lines(streamed->term, 1, 100);
    mark_set_at('b', streamed, (Point){0, row_of(streamed->term, "line 30")});
    pane_free_mirror(streamed);
    ghostty_terminal_new(NULL, &streamed->term, 40, 5);
    write_lines(streamed->term, 1, 120);
    Mark *kept = mark_find('b', "block:streamed");
    expect(kept && mark_place_point(&kept->place, streamed, true, &at) && at.y == row_of(streamed->term, "line 30"),
           "a mark keeps its line when the pane's stream drops");
    mark_free();
    pane_free(streamed);
    app.panes = list;

    // the jump list: a line once, the newest last, at most JUMP_MAX
    for (s32 i = 0; i < JUMP_MAX + 5; i++)
    {
        jump_store(mark_place_make(&pane, true, (Point){0, i}));
    }
    expect(mark_state.jump_count == JUMP_MAX && mark_state.jump_index == JUMP_MAX, "the jump list holds JUMP_MAX");
    jump_store(mark_place_make(&pane, true, (Point){0, 50}));
    expect(mark_state.jump_count == JUMP_MAX, "a line twice is kept once");
    Point newest;
    expect(mark_place_tracked(&mark_state.jumps[JUMP_MAX - 1], &newest) && newest.y == 50, "it is the newest now");
    Point where_from;
    expect(mark_place_tracked(&mark_state.context, &where_from) && where_from.y == 50, "'' is where the jump began");
    command_jumpclear(NULL);
    expect(mark_state.jump_count == 0, ":jumpclear empties it");

    // marks: a-z of the pane, A-Z of any pane, written for the next run
    row = row_of(pane.term, "line 120");
    expect(!mark_set_at('a', &pane, (Point){0, row}) && !mark_set_at('A', &pane, (Point){3, row}), "marks are set");
    expect(mark_set_at('1', &pane, (Point){0, row}) == -1, "a digit isn't a mark");
    clear_error();
    expect(mark_find('a', "block:one") && !mark_find('a', "block:two"), "a-z are the pane's");
    expect(mark_find('A', "block:two") != NULL, "A-Z are any pane's");
    mark_pane_gone(&pane);
    mark_free();
    expect(!mark_state.mark_count, "mark_free frees them");
    expect(mark_find('A', "") && mark_find('a', "block:one"), "the marks are read again");
    expect(!strcmp(mark_find('a', "block:one")->place.line, "line 120") && !mark_find('a', "block:two"),
           "a-z are their buffer's still");
    Mark *global = mark_find('A', "");
    expect(global && !strcmp(global->place.line, "line 120") && global->place.x == 3 &&
               !strcmp(global->place.block_id, "block:one"),
           "it keeps its pane, line and column");
    expect(mark_delete('A', "") && !mark_find('A', ""), "a global mark is deleted");
    mark_free();
    expect(mark_find('A', "") == NULL, "and stays deleted");
    mark_free();

    // a session opens: the marks of the run before on buffers it no longer has go, the others stay
    expect(mark_find('a', "block:one") && !mark_set_at('"', &pane, (Point){0, row}), "a-z outlast A's end");
    mark_free();
    Json *blocks = json_parse("[{\"block_id\":\"block:one\"}]", 26);
    mark_session_blocks("session:test", blocks->child);
    expect(mark_find('a', "block:one") && !mark_find('"', "block:one"),
           "a buffer still there: a-z stay, \" isn't kept");
    mark_session_blocks("session:other", NULL);
    expect(mark_find('a', "block:one") != NULL, "another session's buffers say nothing of it");
    mark_session_blocks("session:test", NULL);
    expect(!mark_find('a', "block:one"), "its buffer is gone: so is the mark");
    mark_free();
    expect(!mark_find('a', "block:one"), "and from the file");
    mark_set_at('c', &pane, (Point){0, row});
    mark_session_blocks("session:test", NULL);
    expect(mark_find('c', "block:one") != NULL, "one set in this run stays (:undo)");
    json_free(blocks);

    // so many a-z in the file: the newest
    for (s32 i = 0; i < MARK_SAVED_MAX + 3; i++)
    {
        snprintf(pane.buffer_id, sizeof pane.buffer_id, "block:%d", i);
        mark_set_at('d', &pane, (Point){0, row});
    }
    copy_text(pane.buffer_id, sizeof pane.buffer_id, "block:one");
    mark_free();
    mark_file_read();
    expect(mark_state.mark_count == MARK_SAVED_MAX && !mark_find('d', "block:2") && mark_find('d', "block:3"),
           "the oldest go");
    mark_free();

    // another rextty's marks, written after this one read the file, stay in it
    char path[600];
    snprintf(path, sizeof path, "%s/rextty/marks.json", dir);
    static const char theirs[] = "{\"marks\":[{\"name\":\"W\",\"session\":\"s\",\"pane\":\"block:w\",\"x\":1,"
                                 "\"from_end\":2,\"line\":\"theirs\"}]}";
    mark_find('Q', ""); // (reads it)
    file_write(path, theirs, sizeof theirs - 1);
    mark_free();
    expect(mark_find('W', "") != NULL, "a mark of another rextty outlasts this one's end");
    expect(!mark_set_at('B', &pane, (Point){0, row}), "a mark is set");
    file_write(path, theirs, sizeof theirs - 1);
    mark_free();
    expect(mark_find('W', "") && mark_find('B', ""), "both rexttys' marks are kept");
    mark_free();

    ghostty_terminal_free(pane.term);
    unlink(path);
    snprintf(path, sizeof path, "%s/rextty/marks.json.lock", dir);
    unlink(path);
    snprintf(path, sizeof path, "%s/rextty", dir);
    rmdir(path);
    rmdir(dir);
    if (!failures)
    {
        printf("marks: all passed\n");
    }
    return failures ? 1 : 0;
}
