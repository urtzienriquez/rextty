// What a hostile program's output, a file's name or another machine's server can send, and what it must not do: write
// past a buffer, free twice, call itself for ever, or run a command here.

#include "../src/rextty.c"
#include "frontend_none.c"

static Pane *panes[4];

static Pane *make_pane(const char *id, s32 w, s32 h)
{
    static u64 last_gen = 100;
    Pane *pane = pane_new(id, id);
    GhosttyTerminal term;
    ghostty_terminal_new(NULL, &term, (u16)w, (u16)h);
    u8 *bytes = NULL;
    u64 size = 0;
    ghostty_snapshot_encode_alloc(term, NULL, &bytes, &size);
    pane->state = PANE_SNAPSHOT, pane->nonce = 1234;
    pane_on_stream_bytes(pane, bytes, size);
    pane_history_finish(pane);
    ghostty_free(NULL, bytes, size);
    ghostty_terminal_free(term);
    pane->w = w, pane->h = h, pane->gen = ++last_gen;
    panes[app.pane_count++] = pane;
    app.panes = panes;
    return pane;
}

static void print(Pane *pane, const char *text)
{
    pane_on_stream_bytes(pane, (const u8 *)text, strlen(text));
}

static void focus(Pane *pane)
{
    copy_text(app.focused, sizeof app.focused, pane->block_id);
    copy_text(app.focused_buffer, sizeof app.focused_buffer, pane->buffer_id);
    normal_sync();
}

// what rextty has for the pane's program, not sent yet
static const char *sent_to(Pane *pane)
{
    PaneInputQueue *queue = pane_input_queue(app.session_id, pane->buffer_id);
    queue->writing = true; // (nothing goes out: it stays here)
    return queue->parts.len ? (char *)queue->parts.p : "";
}

static void press(const char *keys)
{
    key_feed(keys, strlen(keys));
}

static bool server_binds_command(AddressKind kind, const char *command)
{
    app.rex.address.kind = kind;
    char text[400];
    snprintf(text, sizeof text,
             "{\"actions\":[],\"modes\":[],\"bindings\":[{\"keys\":[\"j\"],\"action\":\"rextty.cmd\",\"args\":"
             "{\"command\":\"%s\"}}]}",
             command);
    Json *reply = json_parse(text, strlen(text));
    keymap_on_reply(NULL, reply, NULL);
    json_free(reply);
    app.rex.address.kind = ADDRESS_UNIX;
    return keymap_state.binding_count > 0;
}

static void expect_keys_of_servers(void)
{
    CHECK("this machine's server binds a command", server_binds_command(ADDRESS_UNIX, "lua os.exit(1)"));
    CHECK("another machine's can't", !server_binds_command(ADDRESS_HTTPS, "lua os.exit(1)"));
    CHECK("but gives back rextty's defaults", server_binds_command(ADDRESS_HTTPS, "vnew"));
}

static void expect_links(const char *dir)
{
    char path[PATH_MAX], url[PATH_MAX + 64], jar[PATH_MAX + 16];
    snprintf(jar, sizeof jar, "%s/evil.jar", dir);
    file_write(jar, "x", 1);
    static const char *const names[] = {"evil.jar", "evil%2ejar", "evil%2Ejar#x"};
    for (u64 i = 0; i < array_count(names); i++)
    {
        snprintf(url, sizeof url, "file://%s/%s", dir, names[i]);
        CHECK("a program's file by any spelling", link_file_path(url, path) && link_opens_a_program(path));
    }
    snprintf(url, sizeof url, "file://%s/evil.jar%%00.txt", dir);
    CHECK("a name cut by %00", !link_file_path(url, path));
    snprintf(url, sizeof url, "file://elsewhere.example%s/evil.jar", dir);
    CHECK("another machine's file", !link_file_path(url, path));
    snprintf(url, sizeof url, "file://%s/evil\\056jar", dir);
    CHECK("printf's escapes", !link_file_path(url, path));
    clear_error();

    FilePlace place = {0};
    copy_text(place.path, sizeof place.path, "term://touch$IFS$9x//main.c");
    Buffer command = {0};
    file_editor_command(&command, &place);
    buffer_append_byte(&command, 0);
    CHECK("an editor gets a file, not a URL", strstr((char *)command.p, "./") != NULL);
    buffer_free(&command);
}

// an OSC 8 address of bytes that are no characters: its box at the pointer
static void expect_link_box(void)
{
    Pane *pane = make_pane("block:link", 80, 24);
    Buffer text = {0};
    buffer_append_text(&text, "\x1b]8;;http://a/");
    for (s32 i = 0; i < 1900; i++)
    {
        buffer_append_byte(&text, 0x80);
    }
    buffer_append_text(&text, "\x07link\x1b]8;;\x07");
    buffer_append_byte(&text, 0);
    print(pane, (char *)text.p);
    buffer_free(&text);
    focus(pane);
    link_hover_at(1, 0, false);
    link_box_draw(); // (the sanitizer says if it writes past a line)
}

static void expect_jump_back(void)
{
    Pane *pane = make_pane("block:jump", 40, 5);
    for (s32 i = 1; i <= 100; i++)
    {
        char line[32];
        snprintf(line, sizeof line, "line %d\r\n", i);
        print(pane, line);
    }
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
    press("ggG50G");
    print(pane, "\x1b[H\x1b[2J\x1b[3J"); // (clear: the text of each jump is gone)
    press("<C-o><C-o><C-i>");
    app.mode = MODE_TERMINAL;
    normal_sync();
}

// two labels that name each other's window
static void expect_views_end(void)
{
    const char *text = "{\"windows\":[{\"layers\":[{\"blocks\":[{\"block_id\":\"block:a\",\"label\":\"rextty-view "
                       "block:b\"},{\"block_id\":\"block:b\",\"label\":\"rextty-view block:a\"}]}]}]}";
    Json *view = json_parse(text, strlen(text));
    views_set(view);
    CHECK("one of the two is a buffer's own window", app.second_view_count == 1);
    app.second_view_count = 0;
    json_free(view);
}

// a block here twice (its tab moved to the session kept): output for one isn't given to the other and back
static void expect_followers_end(void)
{
    Pane *a = make_pane("block:twice", 40, 5);
    make_pane("block:twice", 40, 5);
    print(a, "hello");
    CHECK("the output came once", a->state == PANE_LIVE);
}

// a resize applies after the output before it, however the bytes are cut
static void expect_resize_in_order(void)
{
    const char *output = "0123456789ABCDE",
               *resize = "\x1b_rex1;1234;{\"type\":\"resize\",\"cols\":10,\"rows\":5}\x1b\\";
    Pane *whole = make_pane("block:whole", 20, 5), *cut = make_pane("block:cut", 20, 5);
    char both[200];
    snprintf(both, sizeof both, "%s%s", output, resize);
    print(whole, both);
    print(cut, output);
    print(cut, resize);
    u16 whole_x = 0, whole_y = 0, cut_x = 0, cut_y = 0;
    ghostty_terminal_get(whole->term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &whole_x);
    ghostty_terminal_get(whole->term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &whole_y);
    ghostty_terminal_get(cut->term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &cut_x);
    ghostty_terminal_get(cut->term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cut_y);
    CHECK("one read is as two", whole_x == cut_x && whole_y == cut_y);
}

// output that says a shell takes rextty's changes: no line break goes to it bare, which would run the line
static void expect_no_line_run(void)
{
    Pane *pane = make_pane("block:shell", 60, 12);
    sent_to(pane);
    print(pane, "\x1b]133;A\x07$ \x1b]133;B\x07true\r\ntouch x\r\n: \x1b]133;C\x07\r\nout\r\n"
                "\x1b]133;A\x07\x1b]7701;E\x07\x1b]133;B\x07$ ");
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
    buffer_clear(&normal_state.register_text);
    buffer_append_text(&normal_state.register_text, "one\ntwo");
    press("Gp");
    CHECK("the text went", strstr(sent_to(pane), "one") != NULL);
    CHECK("without a line break", !strstr(sent_to(pane), "one\\n"));
    app.mode = MODE_TERMINAL;
    normal_sync();
    normal_edit_is_waiting(); // (what waits is dropped)
}

// a change waits in one pane when the focus goes to another: nothing of it, nor the keys after it, goes there
static void expect_keys_stay(void)
{
    Pane *other = make_pane("block:other", 60, 12), *box = make_pane("block:box", 60, 12);
    sent_to(other), sent_to(box);
    print(other, "menu\r\n> item one\x1b[2;5H");
    print(box, "\x1b[?2004h> hello [x]  brave new world");
    focus(box);
    app.mode = MODE_NORMAL;
    normal_sync();
    press("0wwwwdwihello<CR>");
    CHECK("the change waits", normal_edit.waiting && normal_edit.held_count > 0);
    focus(other);
    for (s32 i = 0; i < 3; i++)
    {
        normal_edit_tick();
    }
    CHECK("the other pane gets nothing", !*sent_to(other));
    CHECK("and nothing waits", !normal_edit.waiting && !normal_edit.held_count);
    app.mode = MODE_TERMINAL;
    normal_sync();
}

s32 main(void)
{
    char dir[] = "/tmp/rextty-hostile-test-XXXXXX", real[PATH_MAX];
    if (!mkdtemp(dir) || !realpath(dir, real))
    {
        printf("FAIL no folder\n");
        return 1;
    }
    setenv("XDG_DATA_HOME", dir, 1);
    app_clean = true;
    options_default();
    app.rex.ws.fd = -1;
    app.drag_div = -1;
    app_resize(80, 24, 0, 0);
    copy_text(app.session_id, sizeof app.session_id, "session:test");
    void (*const tests[])(void) = {expect_keys_of_servers, expect_link_box,      expect_jump_back,
                                   expect_views_end,       expect_followers_end, expect_resize_in_order,
                                   expect_no_line_run,     expect_keys_stay};
    for (u64 i = 0; i < array_count(tests); i++)
    {
        tests[i]();
        while (app.pane_count > 0)
        {
            pane_free(panes[--app.pane_count]);
        }
    }
    expect_links(real);
    char jar[PATH_MAX + 16];
    snprintf(jar, sizeof jar, "%s/evil.jar", real);
    unlink(jar);
    rmdir(dir);
    if (!failures)
    {
        printf("hostile: ok\n");
    }
    return failures ? 1 : 0;
}
