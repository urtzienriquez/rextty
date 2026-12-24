// The keymap rextty builds itself (keymap_build_local) and the bindings it sends Rex: keys split from the defaults
// table ("L c") and from init.lua ("ctrl+b>c").

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect_json(const char *keys, bool is_default, const char *want)
{
    Buffer b = {0};
    if (is_default)
    {
        keymap_keys_json(&b, keymap_default_key_next, keys);
    }
    else
    {
        keymap_keys_json(&b, keymap_user_key_next, keys);
    }
    buffer_append_byte(&b, 0);
    char what[200];
    snprintf(what, sizeof what, "'%s' as JSON: got %s, want %s", keys, (char *)b.p, want);
    CHECK(what, !strcmp((char *)b.p, want));
    buffer_free(&b);
}

// the binding built for these keys (spelled as rextty spells them, joined with spaces) and action, or NULL
static const Binding *binding_of(const char *spelled, const char *action, const char *source)
{
    for (s32 i = 0; i < keymap_state.bindings.count; i++)
    {
        const Binding *b = &keymap_state.bindings.items[i];
        char joined[200] = "";
        u64 used = 0;
        for (s32 k = 0; k < b->key_count; k++)
        {
            text_append(joined, sizeof joined, &used, k ? " " : "", b->spell[k]);
        }
        if (!strcmp(joined, spelled) && !strcmp(b->action, action) && !strcmp(b->source, source))
        {
            return b;
        }
    }
    return NULL;
}

// rextty.keymap.set and the rest, as init.lua would; an error is notified, and said here
static bool lua_runs(const char *code)
{
    clear_error();
    return config_run(code) == 0 && !error_message()[0]; // (an error as it runs is only notified)
}

static bool lua_is(const char *expression)
{
    char code[400];
    snprintf(code, sizeof code, "assert(%s)", expression);
    return lua_runs(code);
}

// the keys typed one after another, the time between them short
static void type_keys(const char *keys)
{
    key_feed(keys, strlen(keys), 0);
}

static void check_mappings(void)
{
    // TERMINAL mode, with no pane: what is left for the program is counted by the functions the keys run
    app.mode = MODE_TERMINAL;
    lua_runs("ran = ''; function note(what) return function() ran = ran .. what end end");
    CHECK("a function", lua_runs("rextty.keymap.set('t', '<M-a>', note('a'))"));
    type_keys("<M-a>");
    CHECK("runs", lua_is("ran == 'a'"));
    CHECK("the right side's keys aren't mapped again", lua_runs("ran = ''; rextty.keymap.set('t', '<M-b>', '<M-a>')"));
    type_keys("<M-b>");
    CHECK("(the program gets them)", lua_is("ran == ''"));
    CHECK("with remap they are", lua_runs("rextty.keymap.set('t', '<M-b>', '<M-a><M-a>', { remap = true })"));
    type_keys("<M-b>");
    CHECK("each of them", lua_is("ran == 'aa'"));
    CHECK("noremap = false is remap",
          lua_runs("ran = ''; rextty.keymap.set('t', '<M-b>', '<M-a>', { noremap = false })"));
    type_keys("<M-b>");
    CHECK("too", lua_is("ran == 'a'"));

    // keys outside ASCII, + and <, and what the shell is to get though rextty has a command of that name
    CHECK("a key that isn't ASCII", lua_runs("rextty.keymap.set('t', 'é', note('e')); ran = ''"));
    type_keys("é");
    CHECK("runs its mapping", lua_is("ran == 'e'"));
    CHECK("with alt", lua_runs("rextty.keymap.set('t', '<M-ñ>', note('n')); ran = ''"));
    type_keys("<M-ñ>");
    CHECK("too, with alt", lua_is("ran == 'n'"));
    const struct
    {
        const char *lhs;
        s32 count;
    } spelled[] = {{"+<CR>", 2}, {"g+<C-a>", 3}, {"+>", 2}, {"<<Space>", 2}, {"<C-<>", 1}, {"ctrl+w>h", 2}, {"é", 1}};
    for (u64 i = 0; i < array_count(spelled); i++)
    {
        Key keys[KEYMAP_MAX_KEYS];
        CHECK(spelled[i].lhs, keymap_parse_keys(spelled[i].lhs, keys) == spelled[i].count);
    }
    CHECK("not the leader", !lua_runs("rextty.opt.leader = 'é'"));
    CHECK("a shell's command", lua_runs("rextty.keymap.set('t', '<F2>', 'echo hi<CR>')"));
    CHECK("not in NORMAL", !lua_runs("rextty.keymap.set('n', '<F2>', 'echo hi')"));
    lua_runs("rextty.keymap.del('t', 'é'); rextty.keymap.del('t', '<M-ñ>'); rextty.keymap.del('t', '<F2>')");
    clear_error();

    // recursion: what starts with its own keys isn't mapped again there; a loop ends with an error, and at once
    CHECK("its own keys first", lua_runs("ran = ''; rextty.keymap.set('t', '<M-c>', '<M-c><M-a>', { remap = true })"));
    type_keys("<M-c>");
    CHECK("run it once", lua_is("ran == 'a'"));
    lua_runs("rextty.keymap.set('t', '<M-d>', '<M-e><M-e>', { remap = true })\n"
             "rextty.keymap.set('t', '<M-e>', '<M-d><M-d>', { remap = true })");
    f64 before = time_now_ms();
    type_keys("<M-d>");
    CHECK("a loop ends quickly", time_now_ms() - before < 200);
    CHECK("and says so", strstr(app.message, "recursive mapping") != NULL);

    // a mapping that begins another
    lua_runs("ran = ''; rextty.keymap.set('t', '<M-f>', note('f')); rextty.keymap.set('t', '<M-f>x', note('x'))");
    type_keys("<M-f>");
    CHECK("the short one waits", keymap_waiting() && lua_is("ran == ''"));
    type_keys("x");
    CHECK("the long one runs", !keymap_waiting() && lua_is("ran == 'x'"));
    type_keys("<M-f><M-a>");
    CHECK("another key: the short one, then that key", !keymap_waiting() && lua_is("ran == 'xfa'"));
    type_keys("<M-f>");
    f64 wake = 1e18, now = time_now_ms();
    key_tick(now, &wake);
    CHECK("time: not yet, and when", keymap_waiting() && wake > now && wake <= now + app.opt.timeout_ms);
    key_tick(now + app.opt.timeout_ms + 1, &wake);
    CHECK("in time it runs", !keymap_waiting() && lua_is("ran == 'xfaf'"));
    app.opt.timeout_ms = -1;
    type_keys("<M-f>");
    key_tick(now + 1e6, &wake);
    CHECK("timeout_ms = false: it waits on", keymap_waiting());
    type_keys("x");
    app.opt.timeout_ms = 1000;
    lua_runs("ran = ''; rextty.keymap.set('t', '<M-f>', note('f'), { nowait = true })");
    type_keys("<M-f>");
    CHECK("nowait", !keymap_waiting() && lua_is("ran == 'f'"));

    // expr, lists, unique, <Nop>, <Cmd>, options that aren't
    lua_runs("ran = ''; rextty.keymap.set('t', '<M-g>', function() return '<M-a>' end, { expr = true, remap = true })");
    type_keys("<M-g>");
    CHECK("expr: the keys it returns", lua_is("ran == 'a'"));
    lua_runs("rextty.keymap.set('t', '<M-g>', function() end, { expr = true, remap = true })");
    type_keys("<M-g>");
    CHECK("expr: nothing returned, nothing typed", lua_is("ran == 'a'"));
    lua_runs("rextty.keymap.set('t', '<M-g>', function() error('no') end, { expr = true, remap = true })");
    type_keys("<M-g>");
    CHECK("expr: a function that fails says so", strstr(app.message, "no") && lua_is("ran == 'a'"));
    for (s32 i = 0; i < 400; i++)
    { // (as a bufferplugin does each time its buffer's program changes)
        MappingOptions how = {.rhs = "x", .desc = "a buffer's own", .buffer_id = "block:other"};
        mapping_set("n", "<M-q>", &how);
        mapping_clear_buffer("block:other");
    }
    CHECK("what cleared mappings held goes", mapping_state.removed_count <= mapping_state.count + 100);
    type_keys("<M-a>");
    CHECK("and the others stay", lua_is("ran == 'aa'"));
    lua_runs("ran = 'a'");
    CHECK("lists of modes and keys",
          lua_runs("rextty.keymap.set({ 'n', 't' }, { '<M-i>', '<M-m>' }, note('l'), { desc = 'listed' })") &&
              lua_is("rextty.keymap.get('n', '<M-m>').desc == 'listed'") &&
              lua_is("rextty.keymap.get('t', '<M-i>').callback ~= nil"));
    CHECK("unique", !lua_runs("rextty.keymap.set('t', '<M-i>', 'x', { unique = true })"));
    CHECK("a wrong option", !lua_runs("rextty.keymap.set('t', '<M-z>', 'x', { rempa = true })"));
    CHECK("names itself", strstr(app.message, "rempa") != NULL);
    CHECK("a mode of Neovim's that isn't here", !lua_runs("rextty.keymap.set('i', 'x', 'y')"));
    CHECK("a name in place of keys",
          !lua_runs("rextty.keymap.set('n', 'Q', 'next-word')") && strstr(app.message, "<Plug>(next-word)"));
    CHECK("a command in place of keys",
          !lua_runs("rextty.keymap.set('n', 'Q', 'tabnew')") && strstr(app.message, ":tabnew<CR>"));
    CHECK("with arguments",
          !lua_runs("rextty.keymap.set('n', 'Q', 'split down')") && strstr(app.message, ":split down<CR>"));
    CHECK("no such <Plug>", !lua_runs("rextty.keymap.set('n', 'Q', '<Plug>(nothing)')"));
    CHECK("<Cmd> with no end", !lua_runs("rextty.keymap.set('n', 'Q', '<Cmd>tabnew')"));
    CHECK("too many keys", !lua_runs("rextty.keymap.set('n', 'abcdefghi', 'x')"));
    lua_runs("ran = ''; rextty.keymap.set('t', '<M-n>', '<Cmd>lua ran = ran .. \"c\"<CR><M-a>', { remap = true })");
    type_keys("<M-n>");
    CHECK("<Cmd>, and the keys after it", lua_is("ran == 'ca'"));

    // what it was before: a default under a mapping, and one taken away
    CHECK("get: a default", lua_is("rextty.keymap.get('n', '<C-w>v').rhs == ':vsplit<CR>'") &&
                                lua_is("rextty.keymap.get('n', 'w').rhs == '<Plug>(next-word)'") &&
                                lua_is("rextty.keymap.get('n', '<C-w>v').desc ~= nil"));
    CHECK("get: nothing", lua_is("tostring(rextty.keymap.get('n', '<F9>')) == 'nil'"));
    CHECK("a mapping over a default",
          lua_runs("rextty.keymap.set('n', 'w', 'b')") && lua_is("rextty.keymap.get('n', 'w').rhs == 'b'"));
    CHECK("del: the default is back",
          lua_runs("rextty.keymap.del('n', 'w')") && lua_is("rextty.keymap.get('n', 'w').rhs == '<Plug>(next-word)'"));
    CHECK("del again: the default goes",
          lua_runs("rextty.keymap.del('n', 'w')") && lua_is("rextty.keymap.get('n', 'w') == nil"));
    const Bind *exact;
    bool longer;
    normal_lookup(&(Key){'w', 0}, 1, false, &exact, &longer);
    CHECK("typed, it does nothing", !exact);
    normal_lookup(&(Key){'w', 0}, 1, true, &exact, &longer);
    CHECK("fed with its own meaning, it does", exact && exact->cmd == M_WORD);
    keymap_remove("n", "<C-w>v");
    keymap_build_local();
    Key split[2];
    keymap_parse_keys("<C-w>v", split);
    app.mode = MODE_NORMAL;
    CHECK("a key taken from Rex's keymap", !keymap_match(split, 2, false).binding);
    CHECK("has its own meaning too", keymap_match(split, 2, true).binding != NULL);
    lua_runs("rextty.keymap.set('n', '<C-w>', note('w'))");
    KeymapMatch match = keymap_match(split, 1, false);
    CHECK("a mapping doesn't wait for rextty's longer keys", match.mapping && !match.waits);
    lua_runs("rextty.keymap.set('v', '<C-w>v', note('v'))");
    CHECK("nor for another mode's", !keymap_match(split, 1, false).waits);
    app.mode = MODE_TERMINAL;

    // :map and its family
    CHECK(":nnoremap", command_run("nnoremap <F5> :split down<CR>") == 0 &&
                           lua_is("rextty.keymap.get('n', '<F5>').rhs == ':split down<CR>'") &&
                           lua_is("rextty.keymap.get('n', '<F5>').remap == false"));
    CHECK(":nmap <nowait>",
          command_run("nm <nowait> <F6> <F5>") == 0 &&
              lua_is("rextty.keymap.get('n', '<F6>').remap and rextty.keymap.get('n', '<F6>').nowait"));
    CHECK(":map is n, v and o", command_run("map <F7> w") == 0 && lua_is("rextty.keymap.get('o', '<F7>').rhs == 'w'") &&
                                    lua_is("rextty.keymap.get('t', '<F7>') == nil"));
    CHECK(":unmap", command_run("unmap <F7>") == 0 && lua_is("rextty.keymap.get('v', '<F7>') == nil"));
    CHECK(":unmap nothing", command_run("unmap <F7>") == -1 && strstr(error_message(), "no such mapping"));
    CHECK("rextty.v outside a mapping", lua_is("rextty.v.count == 0 and rextty.v.count1 == 1"));
    CHECK("list has every field", lua_runs("for _, k in ipairs(rextty.keymap.list()) do\n"
                                           "  assert(k.lhs and k.mode and k.source and (k.rhs or k.callback), k.lhs)\n"
                                           "end"));
    Buffer line = {0};
    lua_runs("rextty.keymap.set('n', '<F8>', '<Cmd>tabnext 3<CR>')");
    Key f8;
    keymap_parse_keys("<F8>", &f8);
    CHECK("the command line it runs", mapping_command_line(mapping_find("normal", "", &f8, 1, &longer), &line) &&
                                          !strcmp((char *)line.p, "tabnext 3"));
    buffer_free(&line);
}

// a buffer's own keys (bufferplugin.c): rextty's bufferplugins map theirs in the focused buffer, and only there
static void check_buffer_keys(void)
{
    char what[200];
    copy_text(app.focused, sizeof app.focused, "help-block");
    copy_text(app.focused_buffer, sizeof app.focused_buffer, "help-block");
    app.mode = MODE_NORMAL;
    for (u64 i = 0; i < array_count(bufferplugin_builtin); i++)
    {
        snprintf(what, sizeof what, "rextty's %s bufferplugin runs", bufferplugin_builtin[i].buffertype);
        mapping_clear_buffer("help-block");
        clear_error();
        bufferplugin_run("help-block", bufferplugin_builtin[i].buffertype);
        CHECK(what, !error_message()[0] && lua_is("rextty.keymap.get('n', '<CR>').buffer == 'help-block'"));
    }
    bufferplugin_run("help-block", "help");
    CHECK("in the help, ]] is a heading", lua_is("rextty.keymap.get('n', ']]').rhs == '<Plug>(next-heading)'"));
    CHECK("and q closes it", lua_is("rextty.keymap.get('n', 'q').rhs == '<Cmd>close<CR>'"));
    copy_text(app.focused, sizeof app.focused, "shell-block");
    copy_text(app.focused_buffer, sizeof app.focused_buffer, "shell-block");
    CHECK("in another buffer, ]] is the next prompt",
          lua_is("rextty.keymap.get('n', ']]').rhs == '<Plug>(next-prompt)'"));
    CHECK("and q isn't the help's", lua_is("rextty.keymap.get('n', 'q') == nil"));
    CHECK("a buffer's key is NORMAL mode's", !lua_runs("rextty.keymap.set('t', 'x', 'y', { buffer = true })"));
    CHECK("of the focused buffer", lua_runs("rextty.keymap.set('n', 'x', 'y', { buffer = 0 })") &&
                                       lua_is("rextty.keymap.get('n', 'x').buffer == 'shell-block'"));
    mapping_clear_buffer("shell-block");
    mapping_clear_buffer("help-block");
    for (s32 i = 0; i < mapping_count(); i++)
    {
        CHECK("the buffer's keys go with it", !mapping_at(i)->buffer_id[0]);
    }
}

s32 main(void)
{
    options_default();
    char leader[48];
    keymap_leader_name(leader, sizeof leader);
    char want[200];
    snprintf(want, sizeof want, "[\"%s\",\"c\"]", leader);
    expect_json("L c", true, want);
    snprintf(want, sizeof want, "[\"%s\",\"w\",\"o\"]", leader);
    expect_json("L w o", true, want);
    expect_json("ctrl+alt+l", true, "[\"ctrl+alt+l\"]");
    expect_json("ctrl+b>c", false, "[\"ctrl+b\",\"c\"]");
    expect_json("ctrl+b", false, "[\"ctrl+b\"]");
    expect_json(">>x", false, "[\">\",\"x\"]"); // (a key can be ">" itself)
    expect_json("ctrl+b>>", false, "[\"ctrl+b\",\">\"]");

    CHECK("a default taken away", !keymap_remove("n", "<leader>wo"));
    keymap_build_local();
    snprintf(want, sizeof want, "%s w o", leader);
    const Binding *removed = binding_of(want, "rextty.cmd", "rextty");
    CHECK("the default is built, and taken away", removed && !removed->ok);
    snprintf(want, sizeof want, "%s w f", leader);
    const Binding *kept = binding_of(want, "rextty.cmd", "rextty");
    CHECK("a default next to it stays", kept != NULL);
    snprintf(want, sizeof want, "%s 3", leader);
    const Binding *args = binding_of(want, "rextty.cmd", "rextty");
    CHECK("a default runs its command line", args && !strcmp(args->args, "{\"command\":\"tabnext 3\"}"));
    char what[200];
    CHECK("and is shown as it",
          action_title(args->action, args->args, what, sizeof what) && !strcmp(what, ":tabnext 3"));
    const Binding *colon = binding_of("shift+;", "rextty.cmdline", "rextty");
    CHECK("':' opens the command line", colon && colon->ok);
    Buffer line = {0};
    CHECK("a Rex action's command line",
          action_command_line("pane.split", "{\"direction\":\"down\"}", &line) && !strcmp((char *)line.p, "new down"));
    buffer_free(&line);
    CHECK("an action needing arguments runs no command without them", !action_command_line("pane.focus", NULL, &line));
    buffer_free(&line);
    snprintf(want, sizeof want, "%s u", leader);
    const Binding *replaced = binding_of(want, "rextty.cmd", "rextty");
    KeymapInfo info;
    CHECK("a default is in force, with its description",
          replaced && keymap_get((s32)(replaced - keymap_state.bindings.items), &info) && info.ok && info.desc);
    CHECK("a mapping over it", !mapping_set("n", "<leader>u", &(MappingOptions){.rhs = "k", .desc = "mine"}));
    CHECK("takes its place", keymap_get((s32)(replaced - keymap_state.bindings.items), &info) && !info.ok);
    mapping_clear();
    keymap_free();

    app_clean = true;
    config_setup();
    keymap_build_local();
    check_mappings();
    check_buffer_keys();
    config_teardown();
    if (!failures)
    {
        printf("keymap: all passed\n");
    }
    return failures != 0;
}
