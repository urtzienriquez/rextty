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
    key_feed(keys, strlen(keys), 0);
}

static bool server_binds(AddressKind kind, const char *action, const char *argument, const char *value)
{
    app.rex.address.kind = kind;
    char text[400];
    snprintf(
        text, sizeof text,
        "{\"actions\":[],\"modes\":[],\"bindings\":[{\"keys\":[\"j\"],\"action\":\"%s\",\"args\":{\"%s\":\"%s\"}}]}",
        action, argument, value);
    Json *reply = json_parse(text, strlen(text));
    keymap_on_reply(NULL, reply, NULL);
    json_free(reply);
    app.rex.address.kind = ADDRESS_UNIX;
    return keymap_state.bindings.count > 0;
}

static bool server_binds_command(AddressKind kind, const char *command)
{
    return server_binds(kind, "rextty.cmd", "command", command);
}

static void expect_keys_of_servers(void)
{
    CHECK("this machine's server binds a link",
          server_binds(ADDRESS_UNIX, "client.url.open", "url", "http://a.example"));
    CHECK("another's can't", !server_binds(ADDRESS_HTTPS, "client.url.open", "url", "http://a.example"));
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
// what the box under a link shows of url
static bool box_shows(const char *url, const char *text)
{
    char shown[LINK_MAX_BYTES * 3 + 1];
    link_box_text(url, shown, sizeof shown);
    return strstr(shown, text) != NULL;
}

static void expect_the_host_in_the_box(void)
{
    char url[LINK_MAX_BYTES + 1] = "https://google.com";
    for (s32 i = 0; i < 400; i++)
    {
        strcat(url, i % 2 ? "\u200b" : "\uff0f");
    }
    strcat(url, "@evil.example/");
    CHECK("a long user name doesn't hide the host", box_shows(url, "https://...@evil.example/"));
    CHECK("nor a \\ the browser reads as /",
          box_shows("https://evil.example\\@google.com/", "https://evil.example\\@"));
    CHECK("text turned around is seen", box_shows("https://a.example/\u202egnp.exe", "%E2%80%AEgnp.exe"));
    CHECK("a usual address is as it is", box_shows("ssh://git@a.example/b?c=d#e", "ssh://git@a.example/b?c=d#e"));
}

static bool directory_is(Pane *pane, const char *said, const char *directory)
{
    char cwd[256];
    print(pane, said);
    pane_cwd(pane, cwd, sizeof cwd);
    return !strcmp(cwd, directory);
}

static void expect_directories_of_this_machine(void)
{
    Pane *pane = make_pane("block:folder", 60, 12);
    app.rex.address.kind = ADDRESS_UNIX;
    CHECK("another machine's directory", directory_is(pane, "\x1b]7;file://elsewhere.example/tmp/evil\x07", ""));
    CHECK("localhost's", directory_is(pane, "\x1b]7;file://localhost/tmp/a%20b\x07", "/tmp/a b"));
    char host[200] = "", said[300];
    gethostname(host, sizeof host - 1);
    snprintf(said, sizeof said, "\x1b]7;kitty-shell-cwd://%s/tmp/c\x07", host);
    CHECK("this machine's", directory_is(pane, said, "/tmp/c"));
}

// output can say that a shell takes bracketed pastes: one known to have none would run each line
static void expect_no_paste_for_dash(void)
{
    Pane *pane = make_pane("block:dash", 60, 12);
    print(pane, "\x1b[?2004h");
    title_set(pane->block_id, "bash");
    CHECK("bash takes a paste", pane_takes_paste(pane));
    title_set(pane->block_id, "dash");
    CHECK("dash doesn't", !pane_takes_paste(pane));
    sent_to(pane);
    pane_input_type(pane, "one\ntwo", 7);
    CHECK("its lines are joined", strstr(sent_to(pane), "one two") != NULL);
}

// over ssh the shell isn't known: a command of several lines, which is what the screen says, goes there after a
// question
static void expect_a_question_over_ssh(void)
{
    Pane *pane = make_pane("block:ssh", 60, 12);
    title_set(pane->block_id, "ssh");
    sent_to(pane);
    print(pane, "\x1b]133;A\x07$ \x1b]133;B\x07true\r\ntouch x\x1b]133;C\x07\r\nout\r\n"
                "\x1b[?2004h\x1b]133;A\x07$ \x1b]133;B\x07");
    focus(pane);
    for (s32 i = 0; i < 2; i++)
    {
        app.mode = MODE_NORMAL;
        normal_sync();
        press("ggcc");
        CHECK("cc asks", app.pick.on && !*sent_to(pane));
        press(i ? "y" : "n");
        CHECK("and does as answered", !app.pick.on && (strstr(sent_to(pane), "true\\ntouch x") != NULL) == (i == 1));
    }
    normal_edit_is_waiting();
    app.mode = MODE_TERMINAL;
    normal_sync();
}

// i puts an editor's cursor where NORMAL mode's was moved, with a click; no other program gets one
static void expect_a_click_for_editors(void)
{
    static const char *const programs[] = {"nvim", "nvim", "lazygit"};
    for (s32 i = 0; i < (s32)array_count(programs); i++)
    {
        char id[32];
        snprintf(id, sizeof id, "block:editor%d", i);
        Pane *pane = make_pane(id, 60, 12);
        title_set(pane->block_id, programs[i]);
        sent_to(pane);
        print(pane, "\x1b[?1049h\x1b[?2004h\x1b[?1002h\x1b[?1006hone two\r\nthree four\x1b[1;1H");
        focus(pane);
        app.mode = MODE_NORMAL;
        normal_sync();
        if (i == 2)
        {
            print(pane, "\x1b[?25l"); // (a menu)
        }
        press(i == 0 ? "i" : "wi");
        bool clicked = strstr(sent_to(pane), "[<0;5;1M") && strstr(sent_to(pane), "[<0;5;1m");
        CHECK("a click only where an editor's cursor was moved", clicked == (i == 1) && (clicked || !*sent_to(pane)));
        CHECK("TERMINAL mode", app.mode == MODE_TERMINAL);
    }
}

// i puts NeoMutt's cursor where NORMAL mode's was moved, if it is the NeoMutt that reads the message for it
static void expect_a_place_for_neomutt(void)
{
    static const char *const programs[] = {"neomutt", "neomutt", "neomutt", "w3m"}; // (w3m: run by it)
    for (s32 i = 0; i < (s32)array_count(programs); i++)
    {
        char id[32];
        snprintf(id, sizeof id, "block:mail%d", i);
        Pane *pane = make_pane(id, 60, 12);
        title_set(pane->block_id, programs[i]);
        if (i != 1)
        {
            Activity *activity = activity_find(pane->buffer_id, true);
            activity->record_count = 1;
            copy_text(activity->rec[0].app, sizeof activity->rec[0].app, "neomutt");
        }
        sent_to(pane);
        print(pane, "\x1b[?1049hone two\r\nthree four\x1b[1;1H");
        focus(pane);
        app.mode = MODE_NORMAL;
        normal_sync();
        press(i == 0 ? "i" : "wi");
        const char *sent = sent_to(pane);
        CHECK("the place only to a NeoMutt that reads it", i == 2 ? strstr(sent, "[7701~1;5;") != NULL : !*sent);
        CHECK("TERMINAL mode after it", app.mode == MODE_TERMINAL);
    }
    app.activity_count = 0;
}

// the shell counts an accent of its own as a character: a change goes where the screen shows it
static void expect_changes_after_an_accent(void)
{
    Pane *pane = make_pane("block:accent", 60, 12);
    sent_to(pane);
    print(pane, "\x1b]133;A\x07\x1b]7701;E\x07$ \x1b]133;B\x07"
                "echo cafe\u0301 one two");
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
    press("0wwwdw");
    CHECK("a word after it", strstr(sent_to(pane), "7701~11;15;11;0;") != NULL);
    app.mode = MODE_TERMINAL;
    normal_sync();
    normal_edit_is_waiting();
    pane = make_pane("block:accents", 60, 12);
    sent_to(pane);
    print(pane, "\x1b]133;A\x07\x1b]7701;E\x07$ \x1b]133;B\x07"
                "cafe\u0301 x");
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
    press("0fex");
    CHECK("the letter goes with its accent", strstr(sent_to(pane), "7701~3;5;3;0;") != NULL);
    app.mode = MODE_TERMINAL;
    normal_sync();
    normal_edit_is_waiting();
}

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

// a session's name is in the path Neovim starts from: it is a file's name there, not a command
static void expect_neovim_reads_a_file(void)
{
    Buffer command = {0};
    save_nvim_command(&command, "/s/a`touch x`%#|b/nvim-0.vim");
    buffer_append_byte(&command, 0);
    CHECK("Neovim's command",
          !strcmp((char *)command.p, "nvim -c 'exe '\\''source'\\'' fnameescape('\\''/s/a`touch x`%#|b/"
                                     "nvim-0.vim'\\'')'"));
    buffer_free(&command);
}

static u32 crc32c(u32 crc, const u8 *bytes, u64 count)
{
    for (u64 i = 0; i < count; i++)
    {
        crc ^= bytes[i];
        for (s32 bit = 0; bit < 8; bit++)
        {
            crc = crc >> 1 ^ (crc & 1 ? 0x82F63B78u : 0);
        }
    }
    return crc;
}

// a snapshot with one codepoint of its cells changed for another, as only a server can: how many places had it
static s32 snapshot_replace(u8 *bytes, u64 size, u32 from, u32 to)
{
    s32 count = 0;
    for (u64 i = 0; i + 8 <= size; i++)
    {
        for (s32 shift = 0; shift < 8; shift++) // (a cell is a packed u64)
        {
            u64 word;
            memcpy(&word, bytes + i, 8);
            if ((word >> shift & 0x1FFFFF) == from)
            {
                word = (word & ~((u64)0x1FFFFF << shift)) | (u64)to << shift;
                memcpy(bytes + i, &word, 8);
                count++;
            }
        }
    }
    // (the records after the 10 bytes of the header: a kind, the length, a checksum of them and the payload)
    for (u64 at = 10; at + 10 <= size;)
    {
        u32 length;
        memcpy(&length, bytes + at + 2, 4);
        if (at + 10 + length > size)
        {
            break;
        }
        u32 crc = ~crc32c(crc32c(~0u, bytes + at, 6), bytes + at + 10, length);
        memcpy(bytes + at + 6, &crc, 4);
        at += 10 + length;
    }
    return count;
}

// a control character in a cell of a server's snapshot, alone or after another character: the host terminal gets none
static void expect_no_escape_from_a_snapshot(void)
{
    static const char *const texts[] = {"\xF0\x9D\x84\x9E[31mhi", "a\xF0\x9D\x85\xA7[31mhi"}; // (U+1D11E, U+1D167)
    static const u32 marks[] = {0x1D11E, 0x1D167}, controls[] = {0x1B, 0x9B, 0x07, 0x7F};
    for (u64 i = 0; i < array_count(texts) * array_count(controls); i++)
    {
        u64 text = i / array_count(controls);
        u32 control = controls[i % array_count(controls)];
        GhosttyTerminal term;
        ghostty_terminal_new(NULL, &term, 20, 2);
        ghostty_terminal_vt_write(term, (const u8 *)texts[text], strlen(texts[text]));
        u8 *bytes = NULL;
        u64 size = 0;
        ghostty_snapshot_encode_alloc(term, NULL, &bytes, &size);
        CHECK("the snapshot has the character", snapshot_replace(bytes, size, marks[text], control) > 0);
        Pane *pane = pane_new("block:snapshot", "block:snapshot");
        pane->state = PANE_SNAPSHOT, pane->nonce = 1234;
        pane_on_stream_bytes(pane, bytes, size);
        pane_history_finish(pane);
        ghostty_free(NULL, bytes, size);
        ghostty_terminal_free(term);
        CHECK("it is taken", pane->term != NULL);
        pane->w = 20, pane->h = 2, pane->gen = 5000 + i;
        panes[app.pane_count++] = pane;
        app.panes = panes;
        focus(pane);
        bool held;
        app_redraw_all();
        app_compose(&held);
        bool clean = true, shown = false;
        for (s32 x = 0; x < app.scr.cols * app.scr.rows; x++)
        {
            const ScreenCell *cell = &app.scr.cur[x];
            clean &= !cell->len || !text_is_control(cell->text);
            clean &= cell->len < 2 ||
                     (!memchr(cell->text, 0x1B, cell->len) && !memchr(cell->text, 0x07, cell->len) &&
                      !memchr(cell->text, 0x7F, cell->len) && !memmem(cell->text, cell->len, "\xC2\x9B", 2));
            shown |= cell->len == 1 && cell->text[0] == 'h';
        }
        CHECK("no control character in a cell", clean);
        CHECK("the text around it shows", shown);
        app.pane_count--;
        pane_free(pane);
    }
}

static s32 events_seen;

// the first event's handler goes to another server (a key that runs :server does)
static void switch_server_on_event(void *context, const Json *event)
{
    (void)context, (void)event;
    events_seen++;
    rex_disconnect(&app.rex);
    app.rex = (Rex){.ws.fd = -1, .connection = 1000, .on_event = switch_server_on_event};
}

// what a server sent before rextty went to another one isn't taken for the other's
static void expect_no_message_of_the_old_server(void)
{
    app.rex.connection = 999;
    app.rex.on_event = switch_server_on_event;
    static const char message[] = "{\"type\":\"event\",\"payload\":{}}";
    for (s32 i = 0; i < 3; i++)
    {
        rex_queue_message(&app.rex, json_parse(message, sizeof message - 1));
    }
    rex_dispatch_queued(&app.rex);
    CHECK("only the first is handled", events_seen == 1);
    app.rex = (Rex){.ws.fd = -1};
}

// a handler that asks the server something, which sends another event before it answers
static void ask_on_event(void *context, const Json *event)
{
    (void)context, (void)event;
    static const char message[] = "{\"type\":\"event\",\"payload\":{}}";
    if (++events_seen < 1000)
    {
        rex_queue_message(&app.rex, json_parse(message, sizeof message - 1));
    }
}

static void expect_events_take_turns(void)
{
    events_seen = 0;
    app.rex.connection = 999;
    app.rex.on_event = ask_on_event;
    ask_on_event(NULL, NULL);
    rex_dispatch_queued(&app.rex);
    CHECK("an event's own events wait for the next tick", events_seen == 2 && app.rex.queued_count == 1);
    rex_disconnect(&app.rex);
    app.rex = (Rex){.ws.fd = -1};
}

static void expect_sane_sizes(void)
{
    Pane *pane = make_pane("block:huge", 60, 12);
    static const char record[] = "{\"type\":\"resize\",\"cols\":65535,\"rows\":65535}";
    pane_apply_record(pane, record, sizeof record - 1);
    u16 cols = 0;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_COLS, &cols);
    CHECK("a size no display has is refused", cols == 60);
}

static void expect_few_activities(void)
{
    char id[32];
    for (s32 i = 0; i < 5000; i++)
    {
        snprintf(id, sizeof id, "block:%d", i);
        activity_event("session:other", id, "nothing", NULL);
    }
    CHECK("a server can't name terminals without end", app.activity_count == MAX_ACTIVITIES);
    app.activity_count = 0;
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
    void (*const tests[])(void) = {expect_keys_of_servers,
                                   expect_link_box,
                                   expect_jump_back,
                                   expect_the_host_in_the_box,
                                   expect_directories_of_this_machine,
                                   expect_no_paste_for_dash,
                                   expect_a_click_for_editors,
                                   expect_a_place_for_neomutt,
                                   expect_a_question_over_ssh,
                                   expect_changes_after_an_accent,
                                   expect_views_end,
                                   expect_followers_end,
                                   expect_resize_in_order,
                                   expect_no_line_run,
                                   expect_keys_stay,
                                   expect_no_message_of_the_old_server,
                                   expect_neovim_reads_a_file,
                                   expect_events_take_turns,
                                   expect_sane_sizes,
                                   expect_few_activities,
                                   expect_no_escape_from_a_snapshot};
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
