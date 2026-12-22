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

int main(void)
{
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
