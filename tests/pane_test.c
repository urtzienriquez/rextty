// A pane's data stream: Rex's records are taken out wherever the chunks are cut, the rest reaches the mirror.

#include "../src/rextty.c"
#include "frontend_none.c"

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

// A snapshot in chunks: the screen is there from READY on, live output after it is applied at once, and the history
// comes above it later (pane_history_restore), with NORMAL's cursor kept on its text.
static void expect_snapshot(u64 chunk)
{
    GhosttyTerminal source = NULL;
    u8 *bytes = NULL;
    u64 size = 0;
    ghostty_terminal_new(NULL, &source, 40, 5);
    for (s32 i = 1; i <= 3000; i++)
    {
        char line[32];
        s32 length = snprintf(line, sizeof line, "line %d\r\n", i);
        ghostty_terminal_vt_write(source, (const u8 *)line, (u64)length);
    }
    GhosttyTerminalScrollbar want = {0}, rows = {0};
    ghostty_terminal_get(source, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &want);
    if (ghostty_snapshot_encode_alloc(source, NULL, &bytes, &size) != GHOSTTY_SUCCESS)
    {
        printf("FAIL snapshot: not encoded\n");
        failures++;
        return;
    }
    Buffer stream = {0};
    buffer_append(&stream, bytes, size);
    buffer_append_text(&stream, "live");
    Pane *pane = pane_new("block:snapshot", "block:snapshot"), *list[1] = {pane};
    app.panes = list, app.pane_count = 1;
    copy_text(app.focused, sizeof app.focused, pane->block_id);
    copy_text(app.focused_buffer, sizeof app.focused_buffer, pane->block_id);
    pane->w = 40, pane->h = 5;
    pane->state = PANE_SNAPSHOT;
    u64 ready_at = 0;
    for (u64 at = 0; at < stream.len; at += chunk)
    {
        pane_on_stream_bytes(pane, stream.p + at, MIN(chunk, stream.len - at));
        ready_at = !ready_at && pane->term ? at + chunk : ready_at;
    }
    char text[12];
    row_text(pane->term, 4, text, sizeof text);
    bool shown = !strncmp(text, "live", 4);
    row_text(pane->term, 3, text, sizeof text);
    shown &= !strncmp(text, "line 3000", 9);
    if (!shown || pane->state != PANE_LIVE || !pane_history_pending(pane) || (chunk < 1000 && ready_at > size / 2))
    {
        printf("FAIL snapshot in chunks of %" PRIu64 ": shown %d, state %d, ready at byte %" PRIu64 " of %" PRIu64 "\n",
               chunk, shown, pane->state, ready_at, size);
        failures++;
    }
    app.mode = MODE_NORMAL;
    normal_enter(false);
    normal_begin();
    Point cursor = {0, normal_rows - 2}; // (on "line 3000")
    normal_state.cur = cursor;
    s32 before = normal_rows, steps = 0;
    while (pane_history_restore(pane, 0) && steps < 10000)
    { // (a page each)
        steps++;
    }
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &rows);
    if (rows.total != want.total || normal_state.cur.y != cursor.y + (s32)rows.total - before || !steps ||
        pane_history_pending(pane) || pane->snapshot.len ||
        mark_find_line(pane->term, (s32)rows.total, 0, "line 3000") != normal_state.cur.y)
    {
        printf("FAIL history in chunks of %" PRIu64 ": %d rows (want %d), cursor %d (was %d of %d), %d steps\n", chunk,
               (s32)rows.total, (s32)want.total, normal_state.cur.y, cursor.y, before, steps);
        failures++;
    }
    normal_leave(false);
    app.mode = MODE_TERMINAL;
    app.panes = NULL, app.pane_count = 0, app.focused[0] = 0;
    pane_free(pane);
    buffer_free(&stream);
    ghostty_free(NULL, bytes, size);
    ghostty_terminal_free(source);
}

static void expect_cursor(const char *what, s32 x, s32 y)
{
    normal_begin();
    if (normal_state.cur.x != x || normal_state.cur.y != y)
    {
        printf("FAIL %s: NORMAL's cursor at %d,%d (want %d,%d)\n", what, normal_state.cur.x, normal_state.cur.y, x, y);
        failures++;
    }
}

static void expect_place(const char *what, const Pane *pane, s32 x, s32 y, s32 want_x, s32 want_y)
{
    s32 at_x = x, at_y = y;
    bool shown = viewport_to_window(pane, &at_x, &at_y);
    s32 back_x = at_x, back_y = at_y;
    viewport_from_window(pane, &back_x, &back_y);
    if (shown != (want_y >= 0) || (shown && (at_x != want_x || at_y != want_y || back_x != x || back_y != y)))
    {
        printf("FAIL viewport, %s: cell %d,%d at %d,%d shown %d (want %d,%d), and back %d,%d\n", what, x, y, at_x, at_y,
               shown, want_x, want_y, back_x, back_y);
        failures++;
    }
}

// A window smaller than its terminal: lines wrap at its width, those the terminal wrapped joined first
static void check_viewport(void)
{
    Pane *pane = pane_new("block:viewport", "block:viewport");
    if (ghostty_terminal_new(NULL, &pane->term, 20, 6) != GHOSTTY_SUCCESS)
    {
        printf("FAIL viewport: no terminal\n");
        failures++;
        return;
    }
    // a line of 25 (the terminal's rows 0 and 1), one of 7 wide characters after a letter (2), a rule (3), "> " (4)
    static const char text[] = "0123456789abcdefghijklmno\r\nx漢字漢字漢字漢\r\n────────────────────\r\n> ";
    ghostty_terminal_vt_write(pane->term, (const u8 *)text, strlen(text));
    pane->w = 8, pane->h = 8, pane->columns_cut = 12;
    viewport_update(pane); // 01234567 89abcdef ghijklmn o / x漢字漢 字漢字漢 / the rule / > / an empty row
    if (pane->view_row_count != 9 || pane->view_rows_used != 8)
    {
        printf("FAIL viewport: %d rows, %d used (want 9, 8)\n", pane->view_row_count, pane->view_rows_used);
        failures++;
    }
    expect_place("a line's start", pane, 0, 0, 0, 0);
    expect_place("wrapped", pane, 8, 0, 0, 1);
    expect_place("across the terminal's rows", pane, 19, 0, 3, 2);
    expect_place("across the terminal's rows", pane, 0, 1, 4, 2);
    expect_place("the line's end", pane, 4, 1, 0, 3);
    expect_place("a wide character that fits", pane, 5, 2, 5, 4);
    expect_place("one that would be cut", pane, 7, 2, 0, 5);
    expect_place("the rule takes one row", pane, 0, 3, 0, 6);
    expect_place("past the window", pane, 12, 3, 0, -1);
    expect_place("the cursor", pane, 2, 4, 2, 7);
    pane->h = 3, pane->rows_cut = 3;
    viewport_update(pane);
    expect_place("few rows: the cursor's are shown", pane, 2, 4, 2, 2);
    expect_place("few rows: the first aren't", pane, 0, 0, 0, -1);
    static const char full_screen[] = "\x1b[?1049h\x1b[2;18H";
    ghostty_terminal_vt_write(pane->term, (const u8 *)full_screen, strlen(full_screen));
    viewport_update(pane);
    expect_place("full screen: cut, at the cursor", pane, 17, 1, 7, 0);
    pane->w = 20, pane->h = 6, pane->rows_cut = pane->columns_cut = 0;
    viewport_update(pane);
    expect_place("the terminal's size", pane, 17, 1, 17, 1);
    pane_free(pane);
}

// A program draws itself again after a resize, the same words wrapped on other rows: the cursor is on them again, in
// the window NORMAL mode is on and in one that keeps its place; and a second window starts with the first one's place.
static void check_redraw(void)
{
    static const char wide[] =
        "one of the lines\r\nsame words here 1 and\r\nsame words here 2 and\r\nthe last line\r\n> ";
    static const char narrow[] = "\x1b[2J\x1b[3J\x1b[Hone of\r\nthe lines\r\nsame words\r\nhere 1 and\r\nsame words\r\n"
                                 "here 2 and\r\nthe last\r\nline\r\n> ";
    Pane *pane = pane_new("block:redraw", "block:redraw"), *second = pane_new("block:second", "block:redraw");
    Pane *list[2] = {pane, second};
    app.panes = list, app.pane_count = 1; // (the second comes with the split)
    pane->gen = ++app.next_gen, second->gen = ++app.next_gen;
    copy_text(app.focused, sizeof app.focused, pane->block_id);
    copy_text(app.focused_buffer, sizeof app.focused_buffer, pane->block_id);
    pane->state = PANE_LIVE;
    if (ghostty_terminal_new(NULL, &pane->term, 24, 5) != GHOSTTY_SUCCESS)
    {
        printf("FAIL redraw: no terminal\n");
        failures++;
        return;
    }
    pane_live(pane, (const u8 *)wide, strlen(wide));
    app.mode = MODE_NORMAL;
    normal_enter(false);
    normal_go_to((Point){5, 2}, false); // (on "words" of the second)
    app.pane_count = 2;
    pane_follow(second, pane);
    Point at = {0};
    normal_read_pane(second);
    if (!second->normal_kept || !normal_place_cursor(second, &at) || at.x != 5 || at.y != 2)
    {
        printf("FAIL a second window's cursor at %d,%d (want 5,2)\n", at.x, at.y);
        failures++;
    }
    for (s32 i = 0; i < 2; i++)
    {
        app_on_pane_resize(list[i], true);
        ghostty_terminal_resize(list[i]->term, 12, 5, 0, 0);
        app_on_pane_resize(list[i], false);
    }
    for (u64 i = 0; i < strlen(narrow); i += 7)
    { // (in pieces, as it comes; the second window gets them too)
        pane_live(pane, (const u8 *)narrow + i, MIN(7, strlen(narrow) - i));
    }
    normal_place_before_frame();
    expect_cursor("on the same words after the program's redraw", 5, 4);
    normal_read_pane(second);
    if (!normal_place_cursor(second, &at) || at.x != 5 || at.y != 4)
    {
        printf("FAIL the window without the focus: the cursor at %d,%d (want 5,4)\n", at.x, at.y);
        failures++;
    }
    normal_leave(false);
    app.mode = MODE_TERMINAL;
    app.panes = NULL, app.pane_count = 0, app.focused[0] = app.focused_buffer[0] = 0;
    pane_free(second);
    pane_free(pane);
}

// NORMAL mode's cursor stays when output moves the program's, but goes with it when the program was just given a key
// that moves it (alt+h/j/k/l in Neovim), until a key moves it
static void expect_cursor_follows_answer(void)
{
    Pane *pane = pane_new("block:answer", "block:answer"), *list[1] = {pane};
    app.panes = list, app.pane_count = 1;
    copy_text(app.focused, sizeof app.focused, pane->block_id);
    copy_text(app.focused_buffer, sizeof app.focused_buffer, pane->block_id);
    pane->w = 40, pane->h = 5;
    ghostty_terminal_new(NULL, &pane->term, 40, 5);
    pane->state = PANE_LIVE;
#define OUTPUT(text) pane_live(pane, (const u8 *)(text), sizeof(text) - 1)
    OUTPUT("\x1b[?1049h\x1b[2;3H");
    app.mode = MODE_NORMAL;
    normal_enter(false);
    OUTPUT("\x1b[4;21H");
    expect_cursor("output by itself", 2, 1);
    normal_follow_answer(time_now_ms() + 1000);
    OUTPUT("\x1b]7701;F=left\a");
    expect_cursor("the focus handed back", 2, 1);
    OUTPUT("\x1b[1;31H");
    expect_cursor("the answer", 30, 0);
    OUTPUT("\x1b[3;11H");
    expect_cursor("the rest of the answer", 10, 2);
    normal_key((Key){.cp = 'h'});
    expect_cursor("a key after it", 9, 2);
    OUTPUT("\x1b[1;1H");
    expect_cursor("output after the key", 9, 2);
    normal_follow_answer(time_now_ms() + 1000);
    normal_key((Key){.cp = 'v'});
    OUTPUT("\x1b[5;5H");
    expect_cursor("a selection", 9, 2);
#undef OUTPUT
    normal_leave(false);
    app.mode = MODE_TERMINAL;
    app.panes = NULL, app.pane_count = 0, app.focused[0] = 0;
    pane_free(pane);
}

// A stream that ends before all of its snapshot came, though its screen shows already (READY came): each try waits
// longer than the one before, and the bytes that came are let go.
static void expect_cut_snapshot_backs_off(void)
{
    GhosttyTerminal source = NULL;
    u8 *bytes = NULL;
    u64 size = 0;
    ghostty_terminal_new(NULL, &source, 40, 5);
    for (s32 i = 0; i < 3000; i++)
    {
        ghostty_terminal_vt_write(source, (const u8 *)"some text\r\n", 11);
    }
    ghostty_snapshot_encode_alloc(source, NULL, &bytes, &size);
    Pane *pane = pane_new("block:cut", "block:cut");
    f64 waited_before = 0;
    for (s32 i = 1; i <= 3; i++)
    {
        s32 ends[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends))
        {
            printf("FAIL cut snapshot: no sockets\n");
            failures++;
            break;
        }
        close(ends[1]);
        pane_free_mirror(pane);
        pane->ws = (WebSocket){.fd = ends[0]};
        pane->state = PANE_SNAPSHOT;
        pane_on_stream_bytes(pane, bytes, size - 100);
        bool shown = pane->term != NULL;
        app_pane_readable(pane);
        f64 waits = pane->retry_at - time_now_ms();
        if (!shown || pane->state != PANE_CLOSED || pane->fails != i || waits <= waited_before ||
            pane_history_pending(pane) || pane->snapshot.len)
        {
            printf("FAIL cut snapshot %d: shown %d, state %d, fails %d, waits %.0f ms, %" PRIu64 " bytes kept\n", i,
                   shown, pane->state, pane->fails, waits, pane->snapshot.len);
            failures++;
        }
        waited_before = waits;
    }
    pane_free(pane);
    ghostty_free(NULL, bytes, size);
    ghostty_terminal_free(source);
}

// Neovim's edge (OSC 7701;F=left): the focus moves only as an answer to a key it was just given, once, from it
static void expect_hand_back(const char *what, const char *stream, bool same_pane, f64 left_ms, s32 want)
{
    u64 n = strlen(stream);
    for (u64 cut = 0; cut <= n; cut++)
    {
        Pane pane = {.nonce = 1234, .gen = 7}, other = {.gen = 8};
        ghostty_terminal_new(NULL, &pane.term, 80, 24);
        app.hand_back = 0;
        navigation_may_hand_back(same_pane ? &pane : &other);
        app.navigate_until = time_now_ms() + left_ms;
        pane_live_write(&pane, (const u8 *)stream, cut);
        pane_live_write(&pane, (const u8 *)stream + cut, n - cut);
        if (app.hand_back != want)
        {
            printf("FAIL %s, cut at %" PRIu64 ": %d (want %d)\n", what, cut, app.hand_back, want);
            failures++;
        }
        buffer_free(&pane.pre);
        ghostty_terminal_free(pane.term);
    }
    app.hand_back = 0;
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

// A picture as chafa sends it (a first chunk without data, raw RGBA, an empty last chunk), larger than libghostty's own
// limit: the pane keeps it.
static void expect_large_image(void)
{
    const s32 width = 2000, height = 1500;
    GhosttyTerminal source = NULL;
    u8 *bytes = NULL;
    u64 size = 0;
    ghostty_terminal_new(NULL, &source, 200, 75);
    if (ghostty_snapshot_encode_alloc(source, NULL, &bytes, &size) != GHOSTTY_SUCCESS)
    {
        printf("FAIL large image: snapshot not encoded\n");
        failures++;
        ghostty_terminal_free(source);
        return;
    }
    Pane *pane = pane_new("block:image", "block:image");
    pane->w = 200, pane->h = 75;
    pane->state = PANE_SNAPSHOT;
    pane_on_stream_bytes(pane, bytes, size);

    static const u8 pixels[3072]; // (4096 bytes of base64)
    Buffer stream = {0};
    buffer_printf(&stream, "\x1b_Ga=T,f=32,s=%d,v=%d,c=200,r=75,i=7,m=1\x1b\\", width, height);
    for (u64 left = (u64)width * (u64)height * 4; left;)
    {
        u64 count = MIN(left, sizeof pixels);
        buffer_append_text(&stream, "\x1b_Gm=1;");
        buffer_append_base64(&stream, pixels, count);
        buffer_append_text(&stream, "\x1b\\");
        left -= count;
    }
    buffer_append_text(&stream, "\x1b_Gm=0\x1b\\");
    pane_on_stream_bytes(pane, stream.p, stream.len);

    ImagePixels image = {0};
    if (pane->state != PANE_LIVE || !pane_image_pixels(pane, 7, &image) || image.w != (u32)width ||
        image.h != (u32)height)
    {
        printf("FAIL large image: state %d, %ux%u (want %dx%d)\n", pane->state, image.w, image.h, width, height);
        failures++;
    }
    pane_free(pane);
    buffer_free(&stream);
    ghostty_free(NULL, bytes, size);
    ghostty_terminal_free(source);
}

int main(void)
{
    static const u64 chunks[] = {1, 7, 100, 4096, 65536, 1 << 24};
    for (s32 i = 0; i < (s32)array_count(chunks); i++)
    {
        expect_snapshot(chunks[i]);
    }
    expect_large_image();
    expect_cursor_follows_answer();
    expect_cut_snapshot_backs_off();
    expect_hand_back("neovim's edge", "\x1b]7701;F=left\a", true, 1000, 1);
    expect_hand_back("neovim's edge, ended with ST", "\x1b]7701;F=right\x1b\\", true, 1000, 4);
    expect_hand_back("only the first answer", "\x1b]7701;F=down\a\x1b]7701;F=up\a", true, 1000, 2);
    expect_hand_back("too late", "\x1b]7701;F=left\a", true, -1, 0);
    expect_hand_back("another pane", "\x1b]7701;F=left\a", false, 1000, 0);
    expect_hand_back("not a direction", "\x1b]7701;F=lefty\a", true, 1000, 0);
    expect_link("osc 8", "see \x1b]8;;https://e.org/x\x1b\\the docs\x1b]8;;\x1b\\ here", 6, 0, "https://e.org/x",
                (PaneLinkSpan){.is_osc8 = true, .x0 = 4, .y0 = 0, .x1 = 11, .y1 = 0});
    expect_link("osc 8 wrapped", "0123456789012345\x1b]8;;https://e.org/w\x1b\\abcdefgh\x1b]8;;\x1b\\", 2, 1,
                "https://e.org/w", (PaneLinkSpan){.is_osc8 = true, .x0 = 16, .y0 = 0, .x1 = 3, .y1 = 1});
    static const char apart[] = "|ab \x1b]8;;https://e.org/n\x1b\\https://e.\x1b]8;;\x1b\\\x1b[2;1H|side "
                                "\x1b]8;;https://e.org/n\x1b\\org\x1b]8;;\x1b\\\x1b[3;1H|"
                                "\x1b]8;;https://e.org/n\x1b\\/n\x1b]8;;\x1b\\ \x1b]8;;https://e.org/o\x1b\\o";
    for (s32 row = 0; row < 3; row++)
    { // (written by a program that wraps its text itself: the same link from any of its rows)
        static const s32 columns[] = {4, 7, 1};
        expect_link("osc 8 rows apart", apart, columns[row], row, "https://e.org/n",
                    (PaneLinkSpan){.is_osc8 = true, .x0 = 4, .y0 = 0, .x1 = 2, .y1 = 2});
    }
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
    check_redraw();
    check_viewport();
    if (failures)
    {
        printf("pane: %d failures\n", failures);
        return 1;
    }
    printf("pane: all passed\n");
    return 0;
}
