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
    char path[PATH_MAX + 16], url[PATH_MAX + 64], jar[PATH_MAX + 16];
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
    static const struct
    {
        const char *starts;
        bool runs;
    } files[] = {{"MZ\x90", true},
                 {"\x7f"
                  "ELF",
                  true},
                 {"#!/bin/sh", true},
                 {"[Desktop Entry]\nExec=x", true},
                 {"# a comment\n[Desktop Entry]\nExec=x", true},
                 {"!<arch>\ndebian-binary", true},
                 {"\xed\xab\xee\xdb", true},
                 {"Mail", false}};
    for (u64 i = 0; i < array_count(files); i++)
    { // (the desktop goes by what is in it)
        snprintf(path, sizeof path, "%s/notes", dir);
        file_write(path, files[i].starts, strlen(files[i].starts));
        CHECK("a program with a plain name", link_opens_a_program(path) == files[i].runs);
        unlink(path);
    }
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
    pane = make_pane("block:mosh", 60, 12);
    title_set(pane->block_id, "mosh-client");
    print(pane, "\x1b[?2004h\x1b]133;A\x07$ \x1b]133;B\x07");
    focus(pane);
    buffer_clear(&normal_state.register_text);
    buffer_append_text(&normal_state.register_text, "one\ntwo");
    for (s32 i = 0; i < 2; i++)
    {
        sent_to(pane);
        buffer_clear(&pane_input_queue(app.session_id, pane->buffer_id)->parts);
        app.mode = MODE_NORMAL;
        normal_sync();
        press("Gp");
        CHECK("p of lines asks", app.pick.on && !*sent_to(pane));
        press(i ? "y" : "n");
        CHECK("and puts them if told to", !app.pick.on && (strstr(sent_to(pane), "one\\ntwo") != NULL) == (i == 1));
        normal_edit_is_waiting();
        app.mode = MODE_TERMINAL;
        normal_sync();
    }
}

static void start_normal(Pane *pane)
{
    app.mode = MODE_TERMINAL;
    normal_sync();
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
}

// a remote shell without marks whose cursor never answers: nothing typed for a change that can't be done goes to the
// command that is there, and lines are asked about
static void expect_nothing_run_far_away(void)
{
    static const char *const changes[] = {"cwmain\r", "ccmake install\r", "0cwrm -i old\r"};
    for (u64 i = 0; i < array_count(changes); i++)
    {
        char id[] = "block:far0";
        id[sizeof id - 2] += (char)i;
        Pane *pane = make_pane(id, 60, 12);
        title_set(pane->block_id, "ssh");
        sent_to(pane);
        buffer_clear(&pane_input_queue(app.session_id, pane->buffer_id)->parts);
        print(pane, "\x1b[?2004h$ echo this is the old line");
        start_normal(pane);
        press(changes[i]);
        for (f64 stop = time_now_ms() + 4000; normal_edit_is_waiting() && time_now_ms() < stop;)
        {
            f64 wake = INFINITY;
            normal_tick(time_now_ms(), &wake);
            usleep(5000);
        }
        CHECK("a refused change runs nothing", app.mode == MODE_NORMAL && !strstr(sent_to(pane), "\\r") &&
                                                   !strstr(sent_to(pane), "make") && !strstr(sent_to(pane), "old"));
    }
    Pane *pane = make_pane("block:prompt", 60, 12);
    title_set(pane->block_id, "ssh");
    print(pane, "\x1b[?2004h$ ");
    start_normal(pane);
    sent_to(pane);
    buffer_clear(&pane_input_queue(app.session_id, pane->buffer_id)->parts);
    buffer_clear(&normal_state.register_text);
    buffer_append_text(&normal_state.register_text, "one\ntwo");
    press("p");
    CHECK("p of lines asks without marks too", app.pick.on && !*sent_to(pane));
    press("n");
    CHECK("no: nothing", !app.pick.on && !*sent_to(pane));
}

// a program that opens the other screen, and closes it: the cursor goes with it
static void expect_the_other_screen(void)
{
    Pane *pane = make_pane("block:screens", 40, 12);
    for (s32 i = 0; i < 100; i++)
    {
        print(pane, "line\r\n");
    }
    print(pane, "$ ");
    start_normal(pane);
    press("3k");
    print(pane, "\x1b[?1049h\x1b[H\x1b[2Jone\r\ntwo\r\nthree\x1b[2;3H");
    normal_begin();
    CHECK("on the program's cursor", normal_state.cur.x == 2 && normal_state.cur.y == 1);
    press("k");
    print(pane, "\x1b[?1049l");
    normal_begin();
    CHECK("and back at the prompt", normal_state.cur.y == 100 && view_off + view_len >= (u64)normal_rows);
}

// as Neovim's
static void expect_neovim_words(void)
{
    Pane *pane = make_pane("block:words", 40, 12);
    print(pane, "x.y bar (b)\r\none\r\n\r\ntwo\r\nthree\r\n\r\nfour\r\n");
    start_normal(pane);
    static const struct
    {
        const char *keys, *yanked;
    } yanks[] = {{"gg0wyw", "."},   {"gg0wwyw", "y "}, {"gg0wwyt ", "y"},       {"gg0Wy2w", "bar ("},
                 {"gg03lyiw", " "}, {"gg0yt ", "x.y"}, {"gg0y$", "x.y bar (b)"}};
    for (u64 i = 0; i < array_count(yanks); i++)
    {
        press(yanks[i].keys);
        const Buffer *text = &normal_state.register_text;
        bool same = text->len == strlen(yanks[i].yanked) && !memcmp(text->p, yanks[i].yanked, text->len);
        CHECK(yanks[i].keys, same);
    }
    print(pane, "\x1b[2J\x1b[H日 foo bar\r\nab cd  ef\r\n\r\n  x");
    press("gg0yw");
    CHECK("yw on a wide character", normal_state.register_text.len == 4);
    press("2G05lvhhhy");
    CHECK("a selection backwards",
          normal_state.register_text.len == 4 && !memcmp(normal_state.register_text.p, " cd ", 4));
    press("4G0wge");
    normal_begin();
    CHECK("ge stops on an empty line", normal_state.cur.y == 2);
    print(pane, "\x1b[2J\x1b[Hx.y bar (b)\r\none\r\n\r\ntwo\r\nthree\r\n\r\nfour\r\n");
    press("4G{"); // (not j: a server bound it above)
    normal_begin();
    CHECK("{ from a paragraph's first line", normal_state.cur.y == 2);
    press("5G}");
    normal_begin();
    CHECK("} from its last", normal_state.cur.y == 5);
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
static void switch_server_on_event(const Json *event)
{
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
static void ask_on_event(const Json *event)
{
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
    ask_on_event(NULL);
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

static s32 images_placed(Pane *pane)
{
    GhosttyKittyGraphics graphics = NULL;
    GhosttyKittyGraphicsPlacementIterator placement = NULL;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &graphics);
    ghostty_kitty_graphics_placement_iterator_new(NULL, &placement);
    ghostty_kitty_graphics_get(graphics, GHOSTTY_KITTY_GRAPHICS_DATA_PLACEMENT_ITERATOR, &placement);
    s32 count = 0;
    while (ghostty_kitty_graphics_placement_next(placement))
    {
        count++;
    }
    ghostty_kitty_graphics_placement_iterator_free(placement);
    return count;
}

// a small file of one-pixel images: each placed one makes the next slower
static void expect_few_images(void)
{
    Pane *pane = make_pane("block:images", 80, 24);
    print(pane, "\x1b_Gf=24,s=1,v=1,a=T,q=2,i=1;AAAA\x1b\\");
    CHECK("an image is placed", images_placed(pane) == 1);
    Buffer text = {0};
    for (s32 i = 1; i <= 10000; i++)
    {
        buffer_printf(&text, "\x1b_Gf=24,s=1,v=1,a=T,q=2,i=%d;AAAA\x1b\\", i);
    }
    print(pane, (char *)text.p);
    buffer_free(&text);
    CHECK("images without end", images_placed(pane) <= IMAGES_PLACED_MAX);
    print(pane, "\x1b_Gf=24,s=1,v=1,a=T,q=2,i=9;AAAA\x1b\\");
    CHECK("and images still come after", images_placed(pane) > 0);
}

// commands of 20 bytes that each put a whole image together again: some are done, the rest left out
static void expect_image_budget(void)
{
    Pane *pane = make_pane("block:frames", 80, 24);
    enum
    {
        SIDE = 1000,
        PIXELS_BYTES = SIDE * SIDE * 4
    };
    ArenaTemp scratch = scratch_begin(NULL);
    u8 *pixels = arena_push(scratch.arena, PIXELS_BYTES);
    Buffer text = {0};
    buffer_printf(&text, "\x1b_Ga=t,f=32,q=2,i=7,s=%d,v=%d;", SIDE, SIDE);
    buffer_append_base64(&text, pixels, PIXELS_BYTES);
    buffer_append_text(&text, "\x1b\\");
    buffer_append_text(&text, "\x1b_Ga=f,q=2,i=7,f=32,s=1,v=1;AAAAAA==\x1b\\");
    for (s32 i = 0; i < 3000; i++)
    { // (both ways to write what starts one)
        buffer_append_text(&text, i % 2 ? "\x1b_Ga=c,q=2,i=7,r=1,c=2\x1b\\" : "\x1b\x01_Ga=c,q=2,i=7,r=1,c=2\x1b\\");
    }
    image_budget.second_at = 0;
    f64 began = time_now_ms();
    print(pane, (char *)text.p);
    CHECK("an animation's commands without end", time_now_ms() - began < 5000);
    CHECK("the budget was spent", image_budget.spent_ms > 0);
    print(pane, "still here");
    buffer_free(&text);
    scratch_end(scratch);
    image_budget.spent_ms = 0;
}

// large pictures one after the other, as a folder of photos: all of them are kept
static void expect_pictures_kept(void)
{
    images_init();
    Pane *pane = make_pane("block:photos", 80, 24);
    enum
    {
        SIDE = 1500
    };
    ArenaTemp scratch = scratch_begin(NULL);
    u8 *pixels = arena_push(scratch.arena, SIDE * SIDE * 3);
    for (u64 i = 0; i < SIDE * SIDE * 3; i++)
    {
        pixels[i] = (u8)(i * 2654435761u >> 24);
    }
    png_image png = {.version = PNG_IMAGE_VERSION, .width = SIDE, .height = SIDE, .format = PNG_FORMAT_RGB};
    png_alloc_size_t size = PNG_IMAGE_PNG_SIZE_MAX(png);
    u8 *file = arena_push(scratch.arena, size);
    CHECK("a PNG", png_image_write_to_memory(&png, file, &size, 0, pixels, 0, NULL));
    Buffer text = {0};
    image_budget.second_at = time_now_ms(), image_budget.spent_ms = 0;
    for (s32 i = 1; i <= 8; i++)
    {
        buffer_clear(&text);
        buffer_printf(&text, "\x1b_Ga=T,f=100,q=2,i=%d;", i);
        buffer_append_base64(&text, file, size);
        buffer_append_text(&text, "\x1b\\");
        print(pane, (char *)text.p);
        CHECK("a large picture is kept", pane_image_exists(pane, (u32)i));
    }
    buffer_free(&text);
    scratch_end(scratch);
}

// sequences that take long each: a turn ends, and what is left comes in the next ones, whole and in order
static void expect_output_in_turns(void)
{
    Pane *pane = make_pane("block:turns", 80, 24);
    pane->state = PANE_LIVE;
    Buffer text = {0};
    buffer_append_text(&text, "\x1b[4h");
    for (s32 i = 0; i < 200; i++)
    {
        buffer_append_text(&text, "x\x1b[65535b");
    }
    buffer_append_text(&text, "\x1b[4l\x1b[2J\x1b[Hthe end");
    pane_turn_until = time_now_ms() + 1;
    pane_on_stream_bytes(pane, text.p, text.len);
    CHECK("the rest waits", pane->waiting.len > 0);
    pane_on_stream_bytes(pane, (const u8 *)", really", 8); // (more comes: after it)
    s32 turns = 1;
    for (; pane->waiting.len && turns < 10000; turns++)
    {
        pane_turn_until = time_now_ms() + 1;
        pane_take_waiting(pane);
    }
    pane_turn_until = INFINITY;
    char shown[32] = "";
    for (s32 x = 0; x < 15; x++)
    {
        GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_ACTIVE, .value = {.coordinate = {.x = (u16)x, .y = 0}}};
        GhosttyGridRef ref = {0};
        GhosttyCell cell = 0;
        u32 codepoint = 0;
        ghostty_terminal_grid_ref(pane->term, point, &ref);
        ghostty_grid_ref_cell(&ref, &cell);
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &codepoint);
        shown[x] = (char)codepoint;
    }
    CHECK("all of it, in order", turns > 2 && !strcmp(shown, "the end, really"));
    buffer_free(&text);
}

// an image must not cover a float, a message or the box that says where a link goes
static void expect_images_under_boxes(void)
{
    Pane pane = {.w = 80, .h = 24};
    PaneImage image = {.col = 1, .row = 1, .w = 80, .h = 160};
    FloatLayer layer = {.x = 3, .y = 3, .w = 4, .h = 4};
    app.floats[0] = layer, app.float_count = 1;
    app.overlays[0] = (OverlayBox){.x = 0, .y = 0, .w = 80, .h = 2}, app.overlay_count = 1;
    ImageRect pieces[IMAGE_PIECES_MAX];
    s32 count = pane_image_pieces(&pane, &image, 24, 8, 16, pieces);
    s64 area = 0;
    bool covers = false;
    for (s32 i = 0; i < count; i++)
    {
        area += (pieces[i].x1 - pieces[i].x0) * (pieces[i].y1 - pieces[i].y0);
        covers |=
            pieces[i].y0 < 32 || (pieces[i].x0 < 56 && pieces[i].x1 > 24 && pieces[i].y0 < 112 && pieces[i].y1 > 48);
    }
    CHECK("an image under a float and a message", !covers && area == 80 * 144 - 32 * 64);
    pane.z = 1;
    count = pane_image_pieces(&pane, &image, 24, 8, 16, pieces);
    CHECK("the float's own image", count == 1);
    app.float_count = app.overlay_count = 0;
}

// a record of Rex's that comes a byte at a time, and very long: read once, not again from its start for each byte
static void expect_long_record(void)
{
    Pane *pane = make_pane("block:record", 80, 24);
    print(pane, "\x1b_rex1;1234;{\"type\":\"child_exited\",\"exit_code\":7,\"more\":\"");
    for (s32 i = 0; i < 300000; i++)
    {
        print(pane, "x");
    }
    print(pane, "\"}");
    print(pane, "\x1b");
    CHECK("a record not ended", !pane->exited);
    print(pane, "\\after");
    CHECK("a record in small pieces", pane->exited && pane->exit_code == 7);
    print(pane, "\x1b_rex1;1234;{\"type\x1b[1mtext");
    CHECK("an ESC ends one that isn't", !pane->pre.len);
}

static bool row_is(s32 y, const char *text)
{
    for (s32 x = 0; text[x]; x++)
    {
        if (normal_codepoint_at((Point){x, y}) != (u32)text[x])
        {
            return false;
        }
    }
    return true;
}

// at the scrollback's limit the oldest rows go, hundreds at once: what is read in NORMAL mode stays where it is
static void expect_reading_goes_on(void)
{
    Pane *pane = make_pane("block:full", 80, 24);
    u64 bytes = 4 << 20, before = 0, total = 0;
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &bytes);
    char line[40];
    s32 n = 0;
    for (; total >= before && n < 100000; n++)
    {
        snprintf(line, sizeof line, "line %06d\r\n", n);
        print(pane, line);
        before = total;
        total = mark_rows(pane->term);
    }
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
    press("<C-u><C-u><C-u>");
    char read[40];
    snprintf(read, sizeof read, "line %06d", n - 60);
    normal_begin();
    normal_state.saved = normal_state.cur;
    normal_on_search_changed(NULL, read);
    while (normal_search_tick())
    {
    }
    Point at = normal_state.cur;
    CHECK("a search in it", normal_state.match_count == 1 && row_is(at.y, read));
    s32 trims = 0;
    for (s32 i = 0; i < 1000; i++)
    {
        s32 y = normal_state.cur.y;
        print(pane, "more\r\n");
        normal_begin();
        trims += normal_state.cur.y < y;
    }
    CHECK("rows went", trims > 0);
    CHECK("the cursor on its text", normal_state.cur.y < at.y && row_is(normal_state.cur.y, read));
    CHECK("the match too", normal_state.match_count == 1 && normal_state.matches[0].start.y == normal_state.cur.y);
    CHECK("the view in the scrollback", view_off + view_len < (u64)normal_rows);
    print(pane, "\x1b[3J\x1b[H\x1b[2Jnew");
    normal_begin();
    CHECK("cleared: at the bottom", view_off + view_len >= (u64)normal_rows && !normal_state.match_count);
    app.mode = MODE_TERMINAL;
    normal_sync();
}

static void expect_few_matches(void)
{
    Pane *pane = make_pane("block:same", 80, 24);
    Buffer text = {0};
    for (s32 i = 0; i < 400000; i++)
    {
        buffer_append_byte(&text, 'a');
    }
    u64 bytes = 16 << 20;
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &bytes);
    print(pane, (char *)text.p);
    buffer_free(&text);
    print(pane, "ab\x7f"
                "cd");
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
    normal_begin();
    CHECK("a DEL is a blank", normal_codepoint_at((Point){2, normal_rows - 1}) != 0x7f);
    normal_search_begin("a", false);
    normal_search_continue(INFINITY);
    CHECK("matches without end", normal_state.match_more && normal_state.match_count < 2 * SEARCH_MATCHES_MAX);
    s32 twice = 0;
    for (s32 i = 1; i < normal_state.match_count; i++)
    {
        twice += normal_point_compare(normal_state.matches[i - 1].start, normal_state.matches[i].start) >= 0;
    }
    CHECK("each once, in order", !twice);
    s32 kept = normal_state.matches[0].start.y;
    CHECK("the first is above those kept", kept > 100 && normal_go_match((Point){79, normal_rows - 1}, false) &&
                                               normal_state.cur.x == 0 && normal_state.cur.y == 0);
    CHECK("the next, one by one", normal_go_match((Point){79, 3}, false) && normal_state.cur.x == 0 &&
                                      normal_state.cur.y == 4 && normal_state.cur_match == -1);
    CHECK("the one before", normal_go_match((Point){0, 4}, true) && normal_state.cur.x == 79 &&
                                normal_state.cur.y == 3 && normal_state.cur_match == -1);
    CHECK("into those kept",
          normal_go_match((Point){normal_state.matches[0].start.x - 1, kept}, false) && normal_state.cur_match == 0);
    CHECK("and back out of them", normal_go_match(normal_state.matches[0].start, true) && normal_state.cur_match == -1);
    CHECK("back from the top: the last",
          normal_go_match((Point){0, 0}, true) && normal_state.cur_match == normal_state.match_count - 1);
    normal_state.cur = (Point){0, 0};
    Point first, again;
    CHECK("n and 81n", normal_motion(M_SEARCH_NEXT, normal_state.cur, 1, 0, &first) && first.x == 1 && first.y == 0 &&
                           normal_motion(M_SEARCH_NEXT, normal_state.cur, 81, 0, &again) && again.x == 1 &&
                           again.y == 1);
    f64 began = time_now_ms();
    CHECK("99999n ends", normal_motion(M_SEARCH_NEXT, normal_state.cur, 99999, 0, &again) &&
                             time_now_ms() - began < 3 * SEARCH_COUNT_MS);
    normal_search_begin("A", true);
    normal_search_continue(INFINITY);
    CHECK("none with this case", !normal_has_matches());
    app.mode = MODE_TERMINAL;
    normal_sync();
}

// a match above those kept, in every way it can be written: wrapped, wide, with accents, in capitals
static void expect_old_matches(void)
{
    Pane *pane = make_pane("block:old", 10, 24);
    u64 bytes = 256 << 20;
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &bytes);
    print(pane, "xxxxxxxNeedle\r\n12345678\u4e16\u754c!\r\ncafe\u0301s\r\nneedles");
    Buffer text = {0};
    static const char *const needles[] = {"needle", "Needle", "\u4e16\u754c", "e\u0301s"};
    static const Point places[] = {{7, 0}, {7, 0}, {8, 2}, {3, 4}};
    s32 found = 0;
    for (u64 i = 0; i < array_count(needles); i++)
    {
        buffer_clear(&text);
        for (s32 j = 0; j < SEARCH_MATCHES_MAX + 5000; j++)
        {
            buffer_printf(&text, "%s ", needles[i]);
        }
        buffer_append_text(&text, "\r\n");
        print(pane, (char *)text.p);
        focus(pane);
        app.mode = MODE_NORMAL;
        normal_sync();
        normal_begin();
        normal_search_begin(needles[i], normal_has_capital(needles[i]));
        normal_search_continue(INFINITY);
        bool went = normal_go_match((Point){9, normal_rows - 1}, false);
        found += went && normal_state.match_more && !normal_point_compare(normal_state.cur, places[i]);
        app.mode = MODE_TERMINAL;
        normal_sync();
    }
    CHECK("the first match of each, in text above those kept", found == (s32)array_count(needles));
    buffer_free(&text);
}

// yw on a line's last word leaves the line break, which would run the line it is put in
static void expect_word_without_break(void)
{
    Pane *pane = make_pane("block:words", 60, 12);
    print(pane, "foo bar\r\n    next");
    focus(pane);
    app.mode = MODE_NORMAL;
    normal_sync();
    press("ggwyw");
    CHECK("yw on the last word",
          normal_state.register_text.len == 3 && !memcmp(normal_state.register_text.p, "bar", 3));
    app.mode = MODE_TERMINAL;
    normal_sync();
}

// messages whole in a frame, in fragments, with a ping between them, and cut anywhere
static void expect_messages(void)
{
    static const u8 frames[] = {0x81, 2, 'h', 'i', 0x01, 1, 'a', 0x89, 1, 'p', 0x80, 1, 'b', 0x82, 0, 0x81, 1, 'z'};
    for (u64 cut = 0; cut <= sizeof frames; cut++)
    {
        WebSocket ws = {.fd = -1};
        char all[32] = "";
        u64 length = 0;
        for (s32 part = 0; part < 2; part++)
        {
            buffer_append(&ws.in, frames + (part ? cut : 0), part ? sizeof frames - cut : cut);
            s32 op;
            const u8 *data;
            u64 size;
            while (websocket_next(&ws, &op, &data, &size) > 0)
            {
                length +=
                    (u64)snprintf(all + length, sizeof all - length, "%d%.*s,", op, (s32)size, (const char *)data);
            }
        }
        CHECK("messages cut in two reads", !strcmp(all, "1hi,1ab,2,1z,"));
        buffer_free(&ws.in), buffer_free(&ws.msg), buffer_free(&ws.out);
    }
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
                                   expect_nothing_run_far_away,
                                   expect_the_other_screen,
                                   expect_neovim_words,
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
                                   expect_few_images,
                                   expect_image_budget,
                                   expect_pictures_kept,
                                   expect_output_in_turns,
                                   expect_images_under_boxes,
                                   expect_long_record,
                                   expect_reading_goes_on,
                                   expect_few_matches,
                                   expect_old_matches,
                                   expect_word_without_break,
                                   expect_messages,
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
