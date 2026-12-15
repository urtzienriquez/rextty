// New shells: which shell a pane runs, rextty's shell integration for bash (prompt marks, the directory), and where
// a new tab or split starts (the focused pane's directory).

// rextty's shell integration for bash: in the startup file of the shells it starts, and a file of its own for any
// other bash to load (shell_bash_integration_file). (clang-format leaves the script as it is.)
// clang-format off
static const char shell_bash_script[] =
    "# rextty's shell integration (bash 4.4 and later). It marks the prompt (OSC 133): where it starts (A, P), where the\n"
    "# command line starts (B), where a command's output starts (C) and how it ended (D). On a resize the terminal clears\n"
    "# the prompt before bash draws it again, so it isn't smeared over the re-wrapped lines. And it says the directory\n"
    "# (OSC 7), for a new pane to start in.\n"
    "if [[ -z \"${__rextty_prompt_ps1+set}\" ]] &&\n"
    "   (( BASH_VERSINFO[0] > 4 || (BASH_VERSINFO[0] == 4 && BASH_VERSINFO[1] >= 4) )); then\n"
    "  __rextty_prompt_ps1=\"\"   # PS1 as this script last marked it (another: the prompt changed, mark it again)\n"
    "  __rextty_executing=\"\"    # a command ran since the last prompt (PS0 sets it)\n"
    "  __rextty_pwd=\"\"\n"
    "\n"
    "  # first of all, before the other prompt commands: how the command ended, its status kept for them\n"
    "  __rextty_status() {\n"
    "    local status=$?\n"
    "    if [[ -n \"$__rextty_executing\" ]]; then\n"
    "      builtin printf '\\e]133;D;%s\\a' \"$status\"\n"
    "      __rextty_executing=\"\"\n"
    "    fi\n"
    "    return $status\n"
    "  }\n"
    "\n"
    "  # last, after them (they may make PS1): the prompt marked, and the directory\n"
    "  __rextty_prompt() {\n"
    "    local status=$?\n"
    "    if [[ \"$PS1\" != \"$__rextty_prompt_ps1\" ]]; then\n"
    "      PS1='\\[\\e]133;P;k=i\\a\\]'$PS1'\\[\\e]133;B\\a\\]'\n"
    "      PS1=\"${PS1//\\\\n/\\\\n$'\\\\[\\\\e]133;P;k=s\\\\a\\\\]'}\" # (a prompt of several lines: the lines after the first)\n"
    "      PS2='\\[\\e]133;P;k=s\\a\\]'$PS2'\\[\\e]133;B\\a\\]'\n"
    "      __rextty_prompt_ps1=$PS1\n"
    "    fi\n"
    "    if [[ \"$PWD\" != \"$__rextty_pwd\" ]]; then\n"
    "      __rextty_pwd=$PWD\n"
    "      builtin printf '\\e]7;kitty-shell-cwd://%s%s\\a' \"${HOSTNAME//[[:cntrl:]]/}\" \"${PWD//[[:cntrl:]]/}\"\n"
    "    fi\n"
    "    builtin printf '\\e]133;A;redraw=last;cl=line\\a'\n"
    "    return $status\n"
    "  }\n"
    "\n"
    "  # PS0 is shown when a command starts (not for an empty line): its output starts here. The arithmetic in an empty\n"
    "  # substring sets __rextty_executing in this shell, and shows nothing.\n"
    "  if [[ \"$PS0\" != *__rextty_executing* ]]; then\n"
    "    PS0+='\\e]133;C;\\a${PS0:0:$((__rextty_executing=1,0))}'\n"
    "  fi\n"
    "\n"
    "  if [[ \"$(builtin declare -p PROMPT_COMMAND 2>/dev/null)\" == \"declare -a\"* ]]; then\n"
    "    PROMPT_COMMAND=(__rextty_status \"${PROMPT_COMMAND[@]}\" __rextty_prompt)\n"
    "  elif [[ -n \"${PROMPT_COMMAND-}\" ]]; then\n"
    "    PROMPT_COMMAND=\"__rextty_status; ${PROMPT_COMMAND%;}; __rextty_prompt\"\n"
    "  else\n"
    "    PROMPT_COMMAND=\"__rextty_status; __rextty_prompt\"\n"
    "  fi\n"
    "fi\n";
// clang-format on

// the shell a new pane runs: the configured one, else the account's
static const char *shell_effective(void)
{
    if (app.opt.shell[0])
    {
        return app.opt.shell;
    }
    const struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_shell && *pw->pw_shell)
    {
        return pw->pw_shell;
    }
    const char *sh = getenv("SHELL");
    return sh ? sh : "";
}

// rextty's bash startup file: what a login shell runs, then rextty's shell integration. Its path in out.
static bool shell_bash_rcfile(char *out, u64 n)
{
    Buffer want = {0};
    buffer_append_text(&want, "# Written by rextty for the bash shells it starts (rextty.opt.shell_integration).\n"
                              "# It runs what a login shell runs, then rextty's shell integration.\n"
                              "[ -r /etc/profile ] && . /etc/profile\n"
                              "for __rextty_rc in ~/.bash_profile ~/.bash_login ~/.profile; do\n"
                              "  [ -r \"$__rextty_rc\" ] && { . \"$__rextty_rc\"; break; }\n"
                              "done\n"
                              "unset __rextty_rc\n");
    buffer_append_text(&want, shell_bash_script);
    bool ok = data_file_write("bash-startup.bash", (const char *)want.p, want.len, out, n);
    buffer_free(&want);
    return ok;
}

// rextty's shell integration alone, for a bash rextty doesn't start (one started from another shell, or over ssh)
// to load from ~/.bashrc (README): written at start, whatever the shell. Loaded twice, it does nothing the second
// time.
static void shell_bash_integration_file(void)
{
    char path[600] = "(no HOME)";
    if (app.opt.shell_integration &&
        !data_file_write("bash-integration.bash", shell_bash_script, sizeof shell_bash_script - 1, path, sizeof path))
    {
        log_message("can't write %s", path);
    }
}

// Bash doesn't mark its prompt, so when a pane is resized it redraws the prompt over re-wrapped lines and smears it.
// As Ghostty does for the bash it starts, rextty's starts with a script that marks the prompt (OSC 133), so the
// terminal clears it first.
static bool shell_bash_rc(char *rc, u64 n)
{
    const char *sh = shell_effective(), *base = strrchr(sh, '/');
    base = base ? base + 1 : sh;
    return app.opt.shell_integration && address_is_local(&app.rex.address) && // (the script is a file here)
           !strcmp(base, "bash") && shell_bash_rcfile(rc, n);
}

// what a shell block runs when it starts something first (a saved session's
// scrollback, then the shell): the shell's argv, each a JSON string after a comma,
// and the name to run it as ("-zsh": a login shell, as Rex starts one)
static void shell_launch(Buffer *b, char *argv0, u64 n)
{
    const char *sh = shell_effective(), *base = strrchr(sh, '/');
    base = base ? base + 1 : sh;
    char rc[600];
    if (!*sh)
    {
        sh = "/bin/sh", base = "sh";
    }
    buffer_append_byte(b, ',');
    json_quote_str(b, sh);
    if (shell_bash_rc(rc, sizeof rc))
    {
        snprintf(argv0, n, "bash");
        buffer_append_text(b, ",\"--rcfile\",");
        json_quote_str(b, rc);
        buffer_append_text(b, ",\"-i\"");
    }
    else
    {
        snprintf(argv0, n, "-%s", base);
    }
}

static bool shell_bash_integration(Buffer *b)
{
    const char *sh = shell_effective();
    char rc[600];
    if (!shell_bash_rc(rc, sizeof rc))
    {
        return false;
    }
    buffer_append_text(b, "\"shell\":\"none\",\"login\":false,\"command\":[");
    json_quote_str(b, sh[0] == '/' ? sh : "bash");
    buffer_append_text(b, ",\"--rcfile\",");
    json_quote_str(b, rc);
    buffer_append_text(b, ",\"-i\"]");
    return true;
}

// a new shell's options: the configured shell (bash with prompt marks)
static void shell_options(Buffer *b, bool comma)
{
    u64 before = b->len;
    if (comma)
    {
        buffer_append_byte(b, ',');
    }
    if (!shell_bash_integration(b))
    {
        b->len = before; // (no comma after all)
        if (app.opt.shell[0])
        {
            if (comma)
            {
                buffer_append_byte(b, ',');
            }
            buffer_append_text(b, "\"shell\":");
            json_quote_str(b, app.opt.shell);
        }
    }
}

// a new shell block: the configured shell (bash with prompt marks), where it starts
static void shell_block(Buffer *b, const char *cwd, const char *program)
{
    buffer_append_text(b, "{\"flavor\":\"" SHELL_FLAVOR "\",\"options\":{");
    u64 start = b->len;
    if (cwd && cwd[0] == '/')
    {
        buffer_append_text(b, "\"cwd\":");
        json_quote_str(b, cwd);
    }
    if (program && *program)
    { // a program in place of the shell, as Neovim's :terminal runs one: by sh (its quotes and pipes), once the
      // user's shell has read its startup files (the PATH they set)
        buffer_append_text(b,
                           b->len > start ? ",\"command\":[\"/bin/sh\",\"-c\"," : "\"command\":[\"/bin/sh\",\"-c\",");
        json_quote_str(b, program);
        buffer_append_byte(b, ']');
        if (app.opt.shell[0])
        {
            buffer_append_text(b, ",\"shell\":");
            json_quote_str(b, app.opt.shell);
        }
    }
    else
    {
        shell_options(b, b->len > start);
    }
    buffer_append_text(b, "}}");
}

// a new tab is made: before the tab it was meant to go before (context: its id; Rex puts a new one last)
static void shell_on_new_tab(void *context, const Json *payload, const Json *error)
{
    const char *id = error ? NULL : json_get_str(payload, "window_id", NULL);
    if (!id)
    {
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"window_id\":");
    json_quote_str(&b, id);
    json_kv(&b, "before_window_id", context);
    session_call("session.move_window", (char *)b.p);
    buffer_free(&b);
}

// a new shell (tab or split) starts in the focused pane's directory: the
// one its shell reported (OSC 7), else its foreground program's, from Rex
static void shell_send_new(const char *method, const char *extra, const char *cwd, const char *program,
                           const char *before_tab)
{
    Buffer b = {0};
    buffer_append_text(&b, extra);
    if (*extra)
    {
        buffer_append_byte(&b, ',');
    }
    buffer_append_text(&b, "\"layout\":{\"block\":");
    shell_block(&b, cwd, program);
    buffer_append_byte(&b, '}');
    if (before_tab && *before_tab)
    {
        session_call_with(method, (char *)b.p, shell_on_new_tab, before_tab, strlen(before_tab) + 1);
    }
    else
    {
        session_call(method, (char *)b.p);
    }
    buffer_free(&b);
}

typedef struct
{
    char method[48];
    char session_id[96]; // (asked in this session: its anchor means nothing in another)
    char extra[800];
    char program[1024];
    char before_tab[96];
} NewShell;

static void shell_on_process_cwd(void *context, const Json *payload, const Json *error)
{
    NewShell *n = context;
    const char *cwd = error ? NULL : json_get_str(json_get(payload, "foreground"), "cwd", NULL);
    if (!strcmp(n->session_id, app.session_id))
    {
        shell_send_new(n->method, n->extra, cwd, n->program, n->before_tab);
    }
}

static void shell_new(const char *method, const char *extra, const char *program, const char *before_tab)
{
    char cwd[4096];
    pane_cwd(pane_focused(), cwd, sizeof cwd);
    if (cwd[0] || !app.focused[0])
    {
        shell_send_new(method, extra, cwd, program, before_tab);
        return;
    }
    NewShell n = {0};
    if (strlen(extra) >= sizeof n.extra || (program && strlen(program) >= sizeof n.program))
    {
        shell_send_new(method, extra, NULL, program, before_tab); // (too long to wait with: in the server's directory)
        return;
    }
    copy_text(n.program, sizeof n.program, program ? program : "");
    copy_text(n.before_tab, sizeof n.before_tab, before_tab ? before_tab : "");
    copy_text(n.method, sizeof n.method, method);
    copy_text(n.session_id, sizeof n.session_id, app.session_id);
    copy_text(n.extra, sizeof n.extra, extra);
    pane_block_method_with(app.focused, "process", "{}", shell_on_process_cwd, &n, sizeof n);
}
