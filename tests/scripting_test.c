// Scripting the terminals: naming panes (targets), text and keys sent as Rex's input parts, the command_finished event
// from a shell's prompt marks wherever the stream is cut, and Lua's timers.

#include "../src/rextty.c"
#include "frontend_none.c"

#undef CHECK // (with the error)
#define CHECK(what, cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            printf("FAIL %s: %s\n", what, error_message());                                                            \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static const char test_view[] =
    "{\"session_id\":\"session:s1\",\"label\":\"work\",\"active_window_id\":\"window:w1\",\"windows\":["
    "{\"window_id\":\"window:w1\",\"label\":\"editor\",\"focused_block_id\":\"block:0000-bbbb22\",\"layers\":["
    "{\"kind\":\"tiled\",\"blocks\":["
    "{\"block_id\":\"block:0000-aaaa11\",\"label\":\"tests\",\"flavor\":\"com.superlogical.terminal.shell\"},"
    "{\"block_id\":\"block:0000-bbbb22\",\"label\":\"shell\",\"flavor\":\"com.superlogical.terminal.shell\"},"
    "{\"block_id\":\"block:0000-cccc33\",\"label\":\"dup\",\"flavor\":\"com.superlogical.terminal.shell\"},"
    "{\"block_id\":\"block:0000-dddd44\",\"label\":\"dup\",\"flavor\":\"com.superlogical.terminal.shell\"}]}]}]}";

static void test_targets(void)
{
    app.view = json_parse(test_view, strlen(test_view));
    copy_text(app.session_id, sizeof app.session_id, "session:s1");
    copy_text(app.session_label, sizeof app.session_label, "work");
    copy_text(app.focused, sizeof app.focused, "block:0000-bbbb22");
    copy_text(app.focused_buffer, sizeof app.focused_buffer, "block:0000-bbbb22");
    PaneInfo info;
    clear_error();
    CHECK("0 is the focused pane", !target_pane("0", &info) && !strcmp(info.block_id, "block:0000-bbbb22"));
    CHECK("no target is the focused pane", !target_pane(NULL, &info) && !strcmp(info.block_id, app.focused));
    CHECK("a name", !target_pane("tests", &info) && !strcmp(info.block_id, "block:0000-aaaa11") &&
                        !strcmp(info.name, "tests") && !strcmp(info.session_name, "work") &&
                        info.tab_index == app.opt.tab_base_index);
    CHECK("Rex's made-up name is a label, not a name", !target_pane("shell", &info) && !info.name[0]);
    CHECK("the end of an id", !target_pane("cc33", &info) && !strcmp(info.block_id, "block:0000-cccc33"));
    CHECK("the whole id", !target_pane("block:0000-dddd44", &info) && !strcmp(info.block_id, "block:0000-dddd44"));
    CHECK("not of this session", target_pane("elsewhere", &info) && strstr(error_message(), "in this session"));
    Pane first = {.block_id = "block:0000-cccc33", .buffer_id = "block:0000-cccc33"},
         second = {.block_id = "block:0000-aaaa11", .buffer_id = "block:0000-aaaa11"}, *panes[] = {&first, &second};
    app.panes = panes, app.pane_count = 2;
    pane_number_new();
    CHECK("numbers, in the order made", second.number == 1 && first.number == 2);
    CHECK("a number", !target_pane("2", &info) && !strcmp(info.block_id, "block:0000-cccc33") && info.number == 2);
    app.pane_count = 1, first.number = 0, app.last_pane_number = 7;
    pane_number_new();
    CHECK("a number isn't given twice", first.number == 8);
    app.panes = NULL, app.pane_count = 0;
    clear_error();
    CHECK("a name two buffers have", target_pane("dup", &info) && strstr(error_message(), "2 buffers are named dup"));
    clear_error();
    CHECK("too short an end names nothing", !target_matches("44", "block:0000-dddd44", ""));
    CHECK("the start of an id names nothing", !target_matches("block:0000", "block:0000-dddd44", ""));
    CHECK("the short id", !strcmp(target_short_id("block:0000-dddd44"), "dddd44"));
    json_free(app.view);
    app.view = NULL;
}

static void expect_parts(const char *what, PaneSendOptions how, const char *text, const char *want)
{
    PaneInputQueue queue = {0};
    const char *kind = how.submit ? "paste" : "text";
    if (how.keys)
    {
        pane_input_add_notation(&queue, kind, text, strlen(text));
    }
    else
    {
        pane_input_add_part(&queue, kind, text, strlen(text));
    }
    if (how.submit)
    {
        pane_input_add_part(&queue, "key", "enter", 5);
    }
    const char *got = queue.parts.len ? (const char *)queue.parts.p : "";
    if (strcmp(got, want) != 0)
    {
        printf("FAIL %s:\n  got  %s\n  want %s\n", what, got, want);
        failures++;
    }
    buffer_free(&queue.parts);
}

static void test_parts(void)
{
    expect_parts("text as it is", (PaneSendOptions){0}, "a<CR>", "{\"text\":\"a<CR>\"}\n");
    expect_parts("keys in Neovim's notation", (PaneSendOptions){.keys = true}, "make<CR>",
                 "{\"text\":\"make\"}\n{\"key\":\"enter\"}\n");
    expect_parts("<lt> and a <...> that names no key", (PaneSendOptions){.keys = true}, "x<lt>y<nope><C-c>",
                 "{\"text\":\"x\"}\n{\"text\":\"<\"}\n{\"text\":\"y<nope>\"}\n{\"key\":\"ctrl+c\"}\n");
    expect_parts("a key alone", (PaneSendOptions){.keys = true}, "<Up>", "{\"key\":\"up\"}\n");
    app.opt.leader = (Key){'b', MOD_CTRL};
    expect_parts("Rex's spelling, and the leader key", (PaneSendOptions){.keys = true}, "<escape><ctrl+d><leader>",
                 "{\"key\":\"esc\"}\n{\"key\":\"ctrl+d\"}\n{\"key\":\"ctrl+b\"}\n");
    expect_parts("a character in <> is text", (PaneSendOptions){.keys = true}, "a<x>b", "{\"text\":\"a<x>b\"}\n");
    expect_parts("submit: a paste, then enter", (PaneSendOptions){.submit = true}, "ls -l\nwc",
                 "{\"paste\":\"ls -l\\nwc\"}\n{\"key\":\"enter\"}\n");
    // a paste longer than a write is one part (text is cut in pieces)
    char *long_text = malloc(40000);
    memset(long_text, 'a', 39999), long_text[39999] = 0;
    PaneInputQueue queue = {0};
    pane_input_add_part(&queue, "paste", long_text, strlen(long_text));
    s32 lines = 0;
    for (u64 i = 0; i < queue.parts.len; i++)
    {
        lines += queue.parts.p[i] == '\n';
    }
    buffer_clear(&queue.parts);
    pane_input_add_part(&queue, "text", long_text, strlen(long_text));
    s32 text_lines = 0;
    for (u64 i = 0; i < queue.parts.len; i++)
    {
        text_lines += queue.parts.p[i] == '\n';
    }
    if (lines != 1 || text_lines != 3)
    {
        printf("FAIL a long paste is one part (%d), text is cut (%d)\n", lines, text_lines);
        failures++;
    }
    buffer_free(&queue.parts);
    free(long_text);
}

// queued events: the session they happened in, a pane's bells once a tick, the rest all kept
static void test_queue(void)
{
    autocmd_queue_count = 0;
    copy_text(app.session_id, sizeof app.session_id, "session:one");
    AutocmdArgs args = {0};
    copy_text(args.pane, sizeof args.pane, "block:a");
    autocmd_emit_later("bell", &args);
    autocmd_emit_later("bell", &args);
    args.has_exit_code = true;
    autocmd_emit_later("command_finished", &args);
    autocmd_emit_later("command_finished", &args);
    copy_text(app.session_id, sizeof app.session_id, "session:two");
    bool ok = autocmd_queue_count == 3 && !strcmp(autocmd_queue[0].args.session, "session:one");
    if (!ok)
    {
        printf("FAIL queued events: %d (want 3), session %s\n", autocmd_queue_count,
               autocmd_queue_count ? autocmd_queue[0].args.session : "-");
        failures++;
    }
    for (s32 i = 0; i < 3000; i++)
    { // (a program that prints D marks without end)
        autocmd_emit_later("command_finished", &args);
    }
    for (s32 i = 0; i <= AUTOCMD_FLOOD + 4; i++)
    { // (a state that changes: the last is how things are)
        copy_text(args.status, sizeof args.status, i == AUTOCMD_FLOOD + 4 ? "done" : "working");
        autocmd_emit_later("agent_changed", &args);
    }
    if (strcmp(autocmd_queue[autocmd_queue_count - 1].args.status, "done"))
    {
        printf("FAIL the last state of a flood is kept\n");
        failures++;
    }
    autocmd_queue_count -= AUTOCMD_FLOOD;
    args.pane[0] = 0;
    autocmd_emit_later("tab_changed", &args);
    if (autocmd_queue_count != 1 + AUTOCMD_FLOOD + 1)
    {
        printf("FAIL a flood of one event leaves room for the others: %d\n", autocmd_queue_count);
        failures++;
    }
    autocmd_queue_count = 0;
    app.session_id[0] = 0;
}

// a shell's D marks (their status) in a stream cut at every byte: a command_finished each, with the status (code -1:
// not looked at)
static void expect_finished(const char *what, const char *stream, s32 events, bool has_code, s32 code)
{
    u64 n = strlen(stream);
    for (u64 cut = 0; cut <= n; cut++)
    {
        Pane pane = {0};
        pane.nonce = 1234;
        copy_text(pane.block_id, sizeof pane.block_id, "block:0000-aaaa11");
        copy_text(pane.buffer_id, sizeof pane.buffer_id, "block:0000-aaaa11");
        if (ghostty_terminal_new(NULL, &pane.term, 80, 24) != GHOSTTY_SUCCESS)
        {
            printf("FAIL %s: no terminal\n", what);
            failures++;
            return;
        }
        autocmd_queue_count = 0;
        // (in three writes: the end of the first is kept for the second, whatever their sizes)
        u64 third = cut / 2;
        pane_live_write(&pane, (const u8 *)stream, third);
        pane_live_write(&pane, (const u8 *)stream + third, cut - third);
        pane_live_write(&pane, (const u8 *)stream + cut, n - cut);
        bool ok = autocmd_queue_count == events;
        for (s32 i = 0; ok && i < autocmd_queue_count; i++)
        {
            const AutocmdArgs *args = &autocmd_queue[i].args;
            ok = !strcmp(autocmd_queue[i].event, "command_finished") && !strcmp(args->pane, pane.block_id) &&
                 args->has_exit_code == has_code && (!has_code || code < 0 || args->exit_code == code);
        }
        if (!ok)
        {
            printf("FAIL %s, cut at %zu: %d events (want %d)\n", what, cut, autocmd_queue_count, events);
            failures++;
        }
        buffer_free(&pane.pre);
        ghostty_terminal_free(pane.term);
    }
    autocmd_queue_count = 0;
}

static void test_finished(void)
{
    expect_finished("a command's status", "ls\r\n\x1b]133;D;127\x07\x1b]133;A\x07$ ", 1, true, 127);
    expect_finished("ST ends the mark", "out\x1b]133;D;0\x1b\\$ ", 1, true, 0);
    expect_finished("no status", "\x1b]133;D\x07", 1, false, 0);
    expect_finished("two commands", "\x1b]133;D;1\x07x\x1b]133;C\x07y\x1b]133;D;2\x07", 2, true, -1);
    expect_finished("a prompt is no command's end", "\x1b]133;A\x07$ \x1b]133;B\x07", 0, false, 0);
}

static void test_timers(void)
{
    app_clean = true;
    config_setup();
    clear_error();
    CHECK("timers set", !config_run("order = ''\n"
                                    "rextty.timer.set(20, function() order = order .. 'b' end)\n"
                                    "rextty.timer.set(0, function() order = order .. 'a' end)\n"
                                    "local count = 0\n"
                                    "every = rextty.timer.set(0, function()\n"
                                    "  count = count + 1; order = order .. 'e'\n"
                                    "  if count == 3 then rextty.timer.del(every) end\n"
                                    "end, { every = 1 })\n"
                                    "gone = rextty.timer.set(0, function() order = order .. 'x' end)\n"
                                    "rextty.timer.del(gone)\n"));
    s32 count;
    async_timers(&count);
    CHECK("three timers wait", count == 3);
    f64 now = time_now_ms();
    async_tick(now + 5);   // (a and e: due; b not yet)
    async_tick(now + 100); // (b, and e again)
    async_tick(now + 200); // (e a third time: then it deletes itself)
    async_tick(now + 300); // (nothing left)
    lua_getglobal(config_lua, "order");
    const char *order = lua_tostring(config_lua, -1);
    // (now+5: a, then e; now+100: e (due at now+6) before b (now+20); now+200: e a third time)
    CHECK("they run in time order, a deleted one never, a repeating one till deleted",
          order && !strcmp(order, "aeebe"));
    if (order && strcmp(order, "aeebe") != 0)
    {
        printf("  order: %s\n", order);
    }
    lua_pop(config_lua, 1);
    async_timers(&count);
    CHECK("no timer is left", count == 0);
    config_teardown();
}

static bool lua_runs(const char *code)
{
    clear_error();
    return config_run(code) == 0 && !error_message()[0]; // (an error as it runs is only notified)
}

static bool lua_is(const char *expression)
{
    char code[500];
    snprintf(code, sizeof code, "local ok = %s; if not ok then error('ran: ' .. tostring(ran), 0) end", expression);
    return lua_runs(code);
}

// the event about a buffer, and whether an autocmd stops what it is before
static s32 buffer_event(const char *event, const char *block_id, const char *program, bool force)
{
    AutocmdArgs args = {0};
    copy_text(args.pane, sizeof args.pane, block_id);
    copy_text(args.program, sizeof args.program, program);
    clear_error();
    return autocmd_emit_closing(event, &args, force);
}

static void test_autocmds(void)
{
    app_clean = true;
    app.view = json_parse(test_view, strlen(test_view));
    copy_text(app.session_id, sizeof app.session_id, "session:s1");
    copy_text(app.session_label, sizeof app.session_label, "work");
    copy_text(app.focused, sizeof app.focused, "block:0000-bbbb22");
    copy_text(app.focused_buffer, sizeof app.focused_buffer, "block:0000-bbbb22");
    config_setup();
    lua_runs("ran = ''; set = rextty.autocmd.set; run = rextty.autocmd.run\n"
             "function note(what) return function(args) ran = ran .. what; last = args end end\n"
             "function fails(f, text) local ok, err = pcall(f)\n"
             "  if ok or not err:find(text, 1, true) then error(tostring(err), 0) end end");

    // events of your own, and their data
    CHECK("a user event",
          lua_runs("set('user', note('u'), { pattern = 'Mine' }); set('user', note('*'))\n"
                   "run('user', { pattern = 'Mine', data = { x = 3 } }); run('user', { pattern = 'Other' })"));
    CHECK("by its name", lua_is("ran == 'u**' and last.match == 'Other' and last.data == nil"));
    CHECK("its data", lua_runs("run('user', { pattern = 'Mine', data = { x = 3 } })") &&
                          lua_is("last.data.x == 3 and last.event == 'user' and last.session == 'session:s1'"));
    CHECK("it needs a name", lua_runs("fails(function() run('user') end, 'needs its name')"));

    // lists, once, true, del
    CHECK("two events, one id", lua_runs("ran = ''; id = set({ 'bell', 'tab_changed' }, note('l'))\n"
                                         "run('bell'); run({ 'tab_changed', 'bell' })") &&
                                    lua_is("ran == 'lll' and #rextty.autocmd.list({ event = 'bell' }) == 1"));
    CHECK("gone together",
          lua_runs("ran = ''; rextty.autocmd.del(id); run('bell'); run('tab_changed')") && lua_is("ran == ''"));
    CHECK("once", lua_runs("set('bell', function() ran = ran .. 'o'; run('bell') end, { once = true })\n"
                           "run('bell'); run('bell')") &&
                      lua_is("ran == 'o'"));
    CHECK("true ends it", lua_runs("ran = ''; n = 0; set('bell', function() n = n + 1; return n == 2 end)\n"
                                   "for i = 1, 5 do run('bell') end") &&
                              lua_is("n == 2 and #rextty.autocmd.list({ event = 'bell' }) == 0"));
    CHECK("one removes the next, and adds one",
          lua_runs("ran = ''; local b; set('bell', function() rextty.autocmd.del(b); set('bell', note('c')) end)\n"
                   "b = set('bell', note('b')); run('bell')") &&
              lua_is("ran == ''") && lua_runs("run('bell')") && lua_is("ran == 'c'"));
    lua_runs("rextty.autocmd.del({ event = 'bell' })");
    CHECK("del(0) isn't all of them",
          lua_runs("id = set('bell', note('z')); assert(not pcall(rextty.autocmd.del, 0))\n"
                   "assert(not pcall(rextty.autocmd.del, 0.5)); assert(#rextty.autocmd.list({ event = 'bell' }) == 1)\n"
                   "rextty.autocmd.del(id)"));
    CHECK("names a command can't have",
          lua_runs("for _, name in ipairs({ '', 'a b', 'a\\tb', '1a', 'ab!', '$', ('x'):rep(64) }) do\n"
                   "assert(not pcall(rextty.command.set, name, print), name) end"));
    CHECK("a command that runs itself ends",
          lua_runs("rextty.command.set('close', function() deep = (deep or 0) + 1; rextty.cmd('close') end)\n"
                   "pcall(rextty.cmd, 'close'); assert(deep > 1 and deep < 100, deep); rextty.command.del('close')"));
    CHECK("a table that holds itself twice",
          lua_runs("local t = {}; t[1] = t; t[2] = t; assert(not pcall(rextty.action.run, 'pane.zoom', t))"));
    clear_error();
    app.message[0] = 0;

    // patterns: a buffer's name or its program; a list; what fits is args.match
    lua_runs("ran = ''; set('buffer_closed', note('n'), { pattern = 'te*' })\n"
             "set('buffer_closed', note('p'), { pattern = { 'nvim', 'cl?ude' } })");
    buffer_event("buffer_closed", "block:0000-aaaa11", "bash", true);
    CHECK("a name", lua_is("ran == 'n' and last.match == 'tests' and last.buffer == 'block:0000-aaaa11'"));
    buffer_event("buffer_closed", "block:0000-bbbb22", "claude", true);
    CHECK("a program", lua_is("ran == 'np' and last.match == 'claude'"));
    AutocmdArgs agent = {.agent = "claude", .status = "blocked"};
    lua_runs("ran = ''; set('agent_changed', note('b'), { pattern = 'blocked' })\n"
             "set('agent_changed', note('d'), { pattern = 'done' })\n"
             "set('agent_changed', note('i'), { pattern = 'claude' })");
    autocmd_emit_with("agent_changed", &agent);
    CHECK("an agent", lua_is("ran == 'bi' and last.agent == 'claude' and last.status == 'blocked'"));
    lua_runs("ran = ''; set('session_changed', note('s'), { pattern = 'work' })");
    autocmd_emit("session_changed");
    CHECK("a session's name", lua_is("ran == 's' and last.match == 'work'"));

    // one buffer's, which go with it
    lua_runs("rextty.autocmd.del({}); ran = ''; set('bell', note('a'), { buffer = 'tests' })\n"
             "set('bell', note('f'), { buffer = true }); set('bell', note('0'), { buf = 0 })");
    buffer_event("bell", "block:0000-aaaa11", "", true);
    CHECK("the buffer named", lua_is("ran == 'a'"));
    buffer_event("bell", "block:0000-bbbb22", "", true);
    CHECK("the focused one", lua_is("ran == 'af0'"));
    AutocmdArgs closed = {.pane = "block:0000-bbbb22"};
    autocmd_emit_with("buffer_closed", &closed);
    CHECK("a closed buffer's go", lua_is("#rextty.autocmd.list() == 1"));
    CHECK("no buffer in a tab's event",
          lua_runs("fails(function() set('tab_changed', note(''), { buffer = 0 }) end, 'about no buffer')"));

    // groups
    CHECK("a group is emptied when it is made again",
          lua_runs("rextty.autocmd.del({}); for i = 1, 3 do local g = rextty.autocmd.group('mine')\n"
                   "  set('bell', note('g'), { group = g }) end; ran = ''; set('bell', note('x')); run('bell')") &&
              lua_is("ran == 'gx' and rextty.autocmd.list({ group = 'mine' })[1].group == 'mine'"));
    CHECK("unless clear is false", lua_runs("rextty.autocmd.group('mine', { clear = false }); ran = ''\n"
                                            "run('bell', { group = 'mine' })") &&
                                       lua_is("ran == 'g'"));
    CHECK("a filter by pattern", lua_runs("set('user', note(''), { pattern = { 'A', 'B' } }); set('user', note(''))\n"
                                          "rextty.autocmd.del({ pattern = 'B' })") &&
                                     lua_is("#rextty.autocmd.list({ event = 'user' }) == 1"));

    // slips are errors, and remove nothing
    CHECK("an unknown option", lua_runs("fails(function() set('bell', note(''), { onec = true }) end, 'onec')"));
    CHECK("an unknown event", lua_runs("fails(function() set('BufEnter', note('')) end, 'buffer_opened')"));
    CHECK("an unknown filter", lua_runs("n = #rextty.autocmd.list()\n"
                                        "fails(function() rextty.autocmd.del({ grup = 'mine' }) end, 'grup')\n"
                                        "fails(function() rextty.autocmd.del({ pattern = { 'B' } }) end, 'pattern')\n"
                                        "fails(function() rextty.autocmd.del() end, 'table')") &&
                                   lua_is("#rextty.autocmd.list() == n"));

    // before something closes: an error stops it, and a ! goes on
    lua_runs("rextty.autocmd.del({}); ran = ''; set('buffer_closing', function() error('not yet', 0) end)\n"
             "set('buffer_closing', note('after'))");
    CHECK("stopped", buffer_event("buffer_closing", "block:0000-aaaa11", "", false) &&
                         !strcmp(error_message(), "not yet") && lua_is("ran == ''"));
    CHECK("forced", !buffer_event("buffer_closing", "block:0000-aaaa11", "", true) && lua_is("ran == 'after'"));

    // the windows a command closes, each said before, and the buffers that end with them
    lua_runs("rextty.autocmd.del({}); ran = ''\n"
             "set('window_closing', function(a) ran = ran .. 'w' .. a.buffer:sub(-1) end)\n"
             "set('tab_closing', function(a) ran = ran .. 't' .. a.match end)\n"
             "set('buffer_closing', function(a) ran = ran .. 'b' .. a.buffer:sub(-1) end)");
    app.opt.hidden = true;
    closing_windows(&(Closing){.block_id = "block:0000-aaaa11"}, false);
    CHECK("a window, its buffer hidden", lua_is("ran == 'w1'"));
    lua_runs("ran = ''");
    closing_windows(&(Closing){.stays_id = "block:0000-bbbb22"}, false);
    CHECK("the others", lua_is("ran == 'w1w3w4'"));
    lua_runs("ran = ''");
    closing_windows(&(Closing){0}, false);
    CHECK("the last ones end their buffers", lua_is("ran == 'w1b1w2b2w3b3w4b4'"));
    app.opt.hidden = false;
    lua_runs("ran = ''");
    closing_windows(&(Closing){.block_id = "block:0000-aaaa11"}, false);
    CHECK("without 'hidden' too", lua_is("ran == 'w1b1'"));
    SecondView second = {.block_id = "block:0000-cccc33", .buffer_id = "block:0000-aaaa11"};
    app.second_views = &second, app.second_view_count = 1;
    lua_runs("ran = ''");
    closing_windows(&(Closing){.block_id = "block:0000-aaaa11"}, false);
    CHECK("not while another window shows it", lua_is("ran == 'w1'"));
    lua_runs("ran = ''");
    closing_windows(&(Closing){.stays_id = "block:0000-bbbb22"}, false);
    CHECK("once, with the last of its windows", lua_is("ran == 'w1w1b1w4b4'"));
    app.second_views = NULL, app.second_view_count = 0;
    options_default();

    // events that cause each other end with an error
    lua_runs("rextty.autocmd.del({}); n = 0; set('bell', function() n = n + 1; run('bell') end)");
    app.message[0] = 0;
    lua_runs("run('bell')");
    CHECK("a loop ends", lua_is("n == 10") && strstr(app.message, "without end"));
    config_teardown();
    json_free(app.view);
    app.view = NULL;
}

int main(void)
{
    test_targets();
    test_parts();
    test_queue();
    test_finished();
    test_timers();
    test_autocmds();
    if (!failures)
    {
        printf("scripting: all passed\n");
    }
    return failures ? 1 : 0;
}
