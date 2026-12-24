// The command line's names: a command runs from its full name, from Neovim's short form of it, or from any beginning
// only it has; an ambiguous beginning runs nothing.

#include "../src/rextty.c"
#include "frontend_none.c"

// typed resolves to want
static void resolves(const char *typed, const char *want)
{
    char name[64], what[160];
    clear_error();
    s32 r = command_resolve(typed, name, sizeof name);
    snprintf(what, sizeof what, "'%s' is %s (got %s: %s)", typed, want, r ? "an error" : name,
             r ? error_message() : "");
    CHECK(what, r == 0 && !strcmp(name, want));
}

// typed names several commands: an error that lists them, and nothing chosen
static void ambiguous(const char *typed, const char *listed)
{
    char name[64], what[200];
    clear_error();
    s32 r = command_resolve(typed, name, sizeof name);
    snprintf(what, sizeof what, "'%s' is ambiguous, naming %s (got %s)", typed, listed, r ? error_message() : name);
    CHECK(what, r == -1 && strstr(error_message(), "ambiguous") && strstr(error_message(), listed));
}

// command_run's error for a line
static void run_fails(const char *line, const char *want)
{
    char what[200];
    s32 r = command_run(line);
    snprintf(what, sizeof what, "':%s' fails with \"%s\" (got %d: %s)", line, want, r, error_message());
    CHECK(what, r == -1 && strstr(error_message(), want));
    clear_error();
}

// a list in columns: padded by what they take on screen, a column no row has left out, its title too; a tab in a
// text from elsewhere starts no column
static void columns_line_up(void)
{
    Arena *arena = arena_create(4096);
    const char *cells[2][4] = {{"1", "", "日本", "a\tb"}, {"22", "", "vim", ""}}, *rows[2];
    for (s32 i = 0; i < 2; i++)
    {
        Buffer row = {.arena = arena};
        for (s32 k = 0; k < 4; k++)
        {
            picker_cell(&row, cells[i][k]);
        }
        buffer_append_byte(&row, 0);
        rows[i] = (char *)row.p;
    }
    const char *titles = picker_align(arena, rows, 2, "#\tnone\tprogram\ttitle");
    CHECK("the titles", !strcmp(titles, "#   program  title"));
    CHECK("a row with wide characters", !strcmp(rows[0], "1   日本     a b"));
    CHECK("a row with nothing last", !strcmp(rows[1], "22  vim      "));
    CHECK("no titles", !picker_align(arena, rows, 0, NULL));
    arena_release(arena);
}

static char picked[64];
static void on_pick(void *context, s32 idx, const char *query, const char *key)
{
    snprintf(picked, sizeof picked, "%d %s %s", idx, query ? query : "-", key ? key : "-");
}

static void press(const char *keys)
{
    for (u64 i = 0, n = strlen(keys); i < n;)
    {
        Key key;
        i += key_feed_next(keys + i, n - i, &key);
        picker_key(key);
    }
}

static void picker_keys_do(void)
{
    for (u64 i = 0; i < array_count(picker_keys); i++)
    { // each is a key, and one of them only in each kind of minibuffer
        for (const char *at = picker_keys[i].keys; *at;)
        {
            Key key;
            u64 size = strcspn(at, " ");
            CHECK(picker_keys[i].keys, key_feed_next(at, size, &key) == size);
            for (u64 j = 0; j < i; j++)
            {
                CHECK(picker_keys[i].keys,
                      !(picker_keys[i].where & picker_keys[j].where) || !picker_keys_have(picker_keys[j].keys, key));
            }
            at += size, at += *at == ' ';
        }
    }
    const char *items[30];
    for (s32 i = 0; i < 30; i++)
    {
        items[i] = i % 2 ? "odd" : "even";
    }
    PickerOptions o = {.keys = {{"<CR>", "take"}, {"<C-x>", "end"}, {"<Tab>", "mark"}}};
    picker_open(items, 30, &o, on_pick, NULL, 0);
    press("<M-G>");
    CHECK("alt+G: the last", picker_chosen() == 29);
    press("<C-p><C-n><C-n>");
    CHECK("and no further", picker_chosen() == 29);
    press("<M-g><C-n>");
    CHECK("alt+g: the first", picker_chosen() == 1);
    press("<F1>");
    CHECK("F1 shows the keys", app.pick.help);
    press("od");
    CHECK("typing goes on", app.pick.help && app.pick.match_count == 15);
    press("<F1>");
    CHECK("F1 hides them", !app.pick.help);
    press("<Tab>");
    CHECK("the list's own key goes before the minibuffer's", !strcmp(picked, "1 od <Tab>"));
    picker_open(items, 30, &o, on_pick, NULL, 0);
    press("<C-S-x>");
    CHECK("with shift too", !strcmp(picked, "0  <C-x>"));
    picker_open(items, 30, &o, on_pick, NULL, 0);
    press("<CR>");
    CHECK("enter", !strcmp(picked, "0  -"));
    picker_open(items, 30, &o, on_pick, NULL, 0);
    press("<C-[>");
    CHECK("closed", !app.pick.on && !strcmp(picked, "-1 - -"));
    o = (PickerOptions){.input = true};
    picker_open(NULL, 0, &o, on_pick, NULL, 0);
    press("one two<C-w>x<C-a>y<C-e><BS><CR>");
    CHECK("a line is edited", !strcmp(picked, "-1 yone  -"));
}

int main(void)
{
    columns_line_up();
    picker_keys_do();
    // the full name
    resolves("tabnew", "tabnew");
    resolves("tabs", "tabs");
    resolves("buffer", "buffer"); // (though buffers, bufferclear... begin so)
    resolves("buffers", "buffers");
    resolves("new", "new");
    // Neovim's window and buffer commands
    resolves("b", "buffer");
    resolves("bd", "bdelete");
    resolves("bdelete", "bdelete");
    resolves("bn", "bnext");
    resolves("bp", "bprevious");
    resolves("ls", "buffers");
    resolves("sb", "sbuffer");
    // a beginning only one name has
    resolves("tabc", "tabclose");
    resolves("tabcl", "tabclose");
    resolves("tabr", "tabrename");
    resolves("vs", "vsplit");
    resolves("sp", "split");
    resolves("vne", "vnew");
    resolves("clo", "close");
    resolves("on", "only");
    resolves("te", "terminal");
    resolves("res", "resize");
    resolves("resu", "resumes");
    resolves("floatc", "floatclose");
    resolves("fontr", "fontreset");
    // Neovim's short forms, where other names begin the same way
    resolves("tabn", "tabnext");
    resolves("tabne", "tabnext");
    resolves("tabm", "tabmove"); // (not tabmute)
    resolves("tabmu", "tabmute");
    resolves("tabp", "tabprevious");
    resolves("tabfir", "tabfirst");
    resolves("tabl", "tablast");
    resolves("tabo", "tabonly");
    resolves("se", "set");
    resolves("h", "help");
    resolves("u", "undo");
    resolves("ec", "echo");
    resolves("norm", "normal");
    resolves("redr", "redraw");
    resolves("mod", "mode");
    resolves("q", "quit");
    resolves("vert", "vertical");
    resolves("res", "resize");
    // more than one: nothing
    resolves("tab", "tab");       // (Neovim's :tab split)
    resolves("tabf", "tabfirst"); // (the only one: Neovim needs "tabfir" for its :tabfind)
    ambiguous("window", "windowfocus");
    ambiguous("float", "floatnew");
    ambiguous("re", "reload");
    resolves("norma", "normal"); // (Neovim's form, from "norm" on)
    resolves("normalc", "normalcommands");
    // no command: the name stays, and the command line says it is unknown
    resolves("zzz", "zzz");
    run_fails("zzz", "unknown command: zzz");
    // command_run: an ambiguous name runs nothing
    run_fails("window", "window: ambiguous");
    run_fails("3window", "window: ambiguous");
    run_fails("tab", "tab: split");
    run_fails("vert zoom", "vertical: resize, split or new");
    run_fails("vert res x", "vertical resize: N");
    run_fails("resize 5x", "resize: left");
    // a short name with a count and with !
    run_fails("3tabn", "tabnext: no tab 3"); // (:3tabnext, and this test has no tabs)
    run_fails("3tabr", "tabrename: takes no count");
    CHECK("':tabc!' runs tabclose", command_run("tabc!") == 0);
    // user commands (Lua's): the exact name first; their names count in what is ambiguous
    UserCommand user[] = {{.name = "tabcool"}, {.name = "tabclose2"}, {.name = "tabmutex"}};
    app.user_commands = user, app.user_command_count = 3;
    resolves("tabcool", "tabcool");
    resolves("tabc", "tabclose");  // (Neovim's form)
    resolves("tabcl", "tabclose"); // (Neovim's form: tabclose2 begins so too)
    resolves("tabco", "tabcool");  // (the only one)
    resolves("tabclose2", "tabclose2");
    ambiguous("tabmu", "tabmutex"); // (tabmute and tabmutex)
    app.user_commands = NULL, app.user_command_count = 0;
    if (failures)
    {
        return 1;
    }
    printf("commands: all passed\n");
    return 0;
}
