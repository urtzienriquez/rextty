// New shells: which shell a pane runs, rextty's shell integration for bash (prompt marks, the directory), and where
// a new tab or split starts (the focused pane's directory).

// rextty's shell integration for bash: in the startup file of the shells it starts, and a file of its own for any
// other bash to load (shell_bash_integration_file). (clang-format leaves the script as it is.)
// clang-format off
static const char shell_bash_script[] =
    "# rextty's shell integration (bash 4.4 and later). It marks the prompt (OSC 133): where it starts (A, P), where the\n"
    "# command line starts (B), where a command's output starts (C) and how it ended (D). On a resize the terminal clears\n"
    "# the prompt before bash draws it again, so it isn't smeared over the re-wrapped lines. And it says the directory\n"
    "# (OSC 7), for a new pane to start in. From bash 5.1, rextty changes the command line in one step (__rextty_edit), and\n"
    "# the prompt says so (OSC 7701;E).\n"
    "if [[ -z \"${__rextty_prompt_ps1+set}\" ]] &&\n"
    "   (( BASH_VERSINFO[0] > 4 || (BASH_VERSINFO[0] == 4 && BASH_VERSINFO[1] >= 4) )); then\n"
    "  __rextty_prompt_ps1=\"\"   # PS1 as this script last marked it (another: the prompt changed, mark it again)\n"
    "  __rextty_executing=\"\"    # a command ran since the last prompt (PS0 sets it)\n"
    "  __rextty_edit_mark=\"\"     # in the prompt when bash takes rextty's changes in one step\n"
    "\n"
    "  # first of all, before the other prompt commands: how the command ended, its status kept for them. The title it\n"
    "  # set goes with it (OSC 2, empty): most programs leave theirs, and the next one may set none\n"
    "  __rextty_status() {\n"
    "    local status=$?\n"
    "    if [[ -n \"$__rextty_executing\" ]]; then\n"
    "      builtin printf '\\e]133;D;%s\\a\\e]2;\\a' \"$status\"\n"
    "      __rextty_executing=\"\"\n"
    "    fi\n"
    "    return $status\n"
    "  }\n"
    "\n"
    "  # last, after them (they may make PS1): the prompt marked, and the directory\n"
    "  __rextty_prompt() {\n"
    "    local status=$?\n"
    "    if [[ \"$PS1\" != \"$__rextty_prompt_ps1\" ]]; then\n"
    "      PS1='\\[\\e]133;P;k=i\\a\\]'$__rextty_edit_mark$PS1'\\[\\e]133;B\\a\\]'\n"
    "      PS1=\"${PS1//\\\\n/\\\\n$'\\\\[\\\\e]133;P;k=s\\\\a\\\\]'}\" # (a prompt of several lines: the lines after the first)\n"
    "      PS2='\\[\\e]133;P;k=s\\a\\]'$PS2'\\[\\e]133;B\\a\\]'\n"
    "      __rextty_prompt_ps1=$PS1\n"
    "    fi\n"
    "    # (each time: a program's output can say another)\n"
    "    builtin printf '\\e]7;kitty-shell-cwd://%s%s\\a' \"${HOSTNAME//[[:cntrl:]]/}\" \"${PWD//[[:cntrl:]]/}\"\n"
    "    builtin printf '\\e]133;A;redraw=last;cl=line\\a'\n"
    "    return $status\n"
    "  }\n"
    "\n"
    "  # A change of the command line in one step, from rextty's NORMAL mode: ESC [ 7701 ~, then FROM;TO;CURSOR;COUNT;\n"
    "  # and COUNT characters (positions count characters): the characters from FROM to TO become those, and the cursor\n"
    "  # goes to CURSOR. What it reads is data, never run; one that isn't well formed changes nothing.\n"
    "  __rextty_number() {\n"
    "    local c\n"
    "    REPLY=\"\"\n"
    "    while IFS= builtin read -r -n 1 -t 1 c; do\n"
    "      if [[ \"$c\" == \";\" ]]; then\n"
    "        [[ \"$REPLY\" == 0 || \"$REPLY\" == [1-9]* ]]\n"
    "        return\n"
    "      fi\n"
    "      [[ \"$c\" == [0-9] && ${#REPLY} -lt 7 ]] || return 1\n"
    "      REPLY+=$c\n"
    "    done\n"
    "    return 1\n"
    "  }\n"
    "  __rextty_edit() {\n"
    "    local from to cursor count text=\"\" REPLY\n"
    "    __rextty_number && from=$REPLY && __rextty_number && to=$REPLY && __rextty_number && cursor=$REPLY &&\n"
    "      __rextty_number && count=$REPLY || return\n"
    "    if (( count > 0 )); then\n"
    "      IFS= builtin read -r -N \"$count\" -t 1 text && (( ${#text} == count )) || return\n"
    "    fi\n"
    "    (( from <= to && to <= ${#READLINE_LINE} )) || return\n"
    "    READLINE_LINE=${READLINE_LINE:0:from}$text${READLINE_LINE:to}\n"
    "    (( cursor <= ${#READLINE_LINE} )) || cursor=${#READLINE_LINE}\n"
    "    READLINE_POINT=$cursor\n"
    "  }\n"
    "  if [[ $- == *i* ]] && (( BASH_VERSINFO[0] > 5 || (BASH_VERSINFO[0] == 5 && BASH_VERSINFO[1] >= 1) )); then\n"
    "    for __rextty_keymap in emacs vi-insert vi-command; do\n"
    "      builtin bind -m \"$__rextty_keymap\" -x '\"\\e[7701~\": __rextty_edit' 2>/dev/null\n"
    "    done\n"
    "    unset __rextty_keymap\n"
    "    __rextty_character=é # (without UTF-8 bash counts bytes, and rextty characters)\n"
    "    (( ${#__rextty_character} == 1 )) && __rextty_edit_mark='\\[\\e]7701;E\\a\\]'\n"
    "    unset __rextty_character\n"
    "  fi\n"
    "\n"
    "  # PS0 is shown when a command starts (not for an empty line): its output starts here. The arithmetic in an empty\n"
    "  # substring sets __rextty_executing in this shell, and shows nothing.\n"
    "  if [[ \"${PS0-}\" != *__rextty_executing* ]]; then\n"
    "    PS0+='\\e]133;C;\\a${PS0:0:$((__rextty_executing=1,0))}'\n"
    "  fi\n"
    "\n"
    "  if [[ \"$(builtin declare -p PROMPT_COMMAND 2>/dev/null)\" == \"declare -a\"* ]]; then\n"
    "    PROMPT_COMMAND=(__rextty_status \"${PROMPT_COMMAND[@]}\" __rextty_prompt)\n"
    "  elif [[ -n \"${PROMPT_COMMAND-}\" ]]; then\n"
    "    PROMPT_COMMAND=$'__rextty_status\\n'\"$PROMPT_COMMAND\"$'\\n__rextty_prompt' # (lines: yours may end in ;)\n"
    "  else\n"
    "    PROMPT_COMMAND=\"__rextty_status; __rextty_prompt\"\n"
    "  fi\n"
    "  builtin export -n PROMPT_COMMAND # (a bash started from this one may not have these functions)\n"
    "fi\n";
// clang-format on

// rextty's shell integration for zsh: the .zshenv of a folder of rextty's, which zsh starts with as its ZDOTDIR
// (shell_kept_options). (clang-format leaves the script as it is.)
// clang-format off
static const char shell_zsh_script[] =
    "# rextty's shell integration for zsh (rextty.opt.shell_integration), as Ghostty's. rextty starts zsh with ZDOTDIR\n"
    "# here: this puts it back and reads your own .zshenv (zsh then reads your other startup files from your ZDOTDIR).\n"
    "# At the first prompt, after them, it marks the prompt (OSC 133: A where it starts, B where the command line starts,\n"
    "# C and D around a command) and tells rextty the command line's length and cursor at each redraw (OSC 7701), so that\n"
    "# NORMAL mode can change it (an autosuggestion after it isn't part of it), in one step (__rextty_edit: the prompt says\n"
    "# so, OSC 7701;E).\n"
    "if [[ -n \"${REXTTY_ZSH_ZDOTDIR+set}\" ]]; then\n"
    "  builtin export ZDOTDIR=\"$REXTTY_ZSH_ZDOTDIR\"\n"
    "  builtin unset REXTTY_ZSH_ZDOTDIR\n"
    "else\n"
    "  builtin unset ZDOTDIR\n"
    "fi\n"
    "builtin typeset __rextty_file=\"${ZDOTDIR-$HOME}/.zshenv\"\n"
    "[[ ! -r \"$__rextty_file\" ]] || builtin source -- \"$__rextty_file\"\n"
    "builtin unset __rextty_file\n"
    "\n"
    "if [[ -o interactive && -z \"${__rextty_loaded-}\" ]]; then\n"
    "  builtin typeset -g __rextty_loaded=1 __rextty_running= __rextty_ps1= __rextty_ps2= __rextty_marked= __rextty_fd=1\n"
    "  { builtin zmodload zsh/system && builtin sysopen -o cloexec -wu __rextty_fd -- /dev/tty } 2>/dev/null\n"
    "\n"
    "  # first of the precmd hooks (another may set a title): the title that the command set goes with it (OSC 2, empty):\n"
    "  # most programs leave theirs, and the next one may set none\n"
    "  __rextty_title() {\n"
    "    [[ -z $__rextty_running ]] || builtin print -nu $__rextty_fd '\\e]2;\\a'\n"
    "  }\n"
    "\n"
    "  # last of the precmd hooks (the others may make the prompt): how the command ended, and the prompt marked\n"
    "  __rextty_precmd() {\n"
    "    builtin local cmd_status=$?\n"
    "    if [[ -n $__rextty_running ]]; then\n"
    "      builtin print -nu $__rextty_fd \"\\e]133;D;$cmd_status\\a\"\n"
    "      __rextty_running=\n"
    "    fi\n"
    "    # the directory (OSC 7), each time: a program's output can say another\n"
    "    builtin print -rnu $__rextty_fd -- $'\\e]7;kitty-shell-cwd://'\"${HOST//[[:cntrl:]]/}${PWD//[[:cntrl:]]/}\"$'\\a'\n"
    "    if [[ $PS1 != $__rextty_marked ]]; then\n"
    "      builtin local line_break=$'\\n' continuation=$'%{\\e]133;P;k=s\\a%}'\n"
    "      __rextty_ps1=$PS1 __rextty_ps2=$PS2\n"
    "      [[ $PS1 == *[^%]% || $PS1 == % ]] && PS1=$PS1%\n"
    "      [[ $PS2 == *[^%]% || $PS2 == % ]] && PS2=$PS2%\n"
    "      PS1=$'%{\\e]133;A;cl=line\\a%}'\"$__rextty_edit_mark${PS1//$line_break/$line_break$continuation}\"$'%{\\e]133;B\\a%}'\n"
    "      PS2=$continuation\"$PS2\"$'%{\\e]133;B\\a%}'\n"
    "      __rextty_marked=$PS1\n"
    "    fi\n"
    "  }\n"
    "\n"
    "  # a command starts: the other hooks see the prompt as it was, and its output is marked\n"
    "  __rextty_preexec() {\n"
    "    if [[ $PS1 == $__rextty_marked ]]; then\n"
    "      PS1=$__rextty_ps1 PS2=$__rextty_ps2\n"
    "    fi\n"
    "    __rextty_marked=\n"
    "    builtin print -nu $__rextty_fd '\\e]133;C\\a'\n"
    "    __rextty_running=1\n"
    "  }\n"
    "\n"
    "  # each redraw of the command line: its length and the cursor, in characters\n"
    "  __rextty_line() {\n"
    "    builtin print -nu $__rextty_fd \"\\e]7701;${#BUFFER};$CURSOR\\a\"\n"
    "  }\n"
    "\n"
    "  # A change of the command line in one step, from rextty's NORMAL mode: ESC [ 7701 ~, then FROM;TO;CURSOR;COUNT;\n"
    "  # and COUNT characters (positions count characters): the characters from FROM to TO become those, and the cursor\n"
    "  # goes to CURSOR. What it reads is data, never run; one that isn't well formed changes nothing.\n"
    "  __rextty_number() {\n"
    "    builtin local c\n"
    "    REPLY=\n"
    "    while builtin read -k 1 -t 1 c; do\n"
    "      if [[ $c == ';' ]]; then\n"
    "        [[ $REPLY == 0 || $REPLY == [1-9]* ]]\n"
    "        return\n"
    "      fi\n"
    "      [[ $c == [0-9] && $#REPLY -lt 7 ]] || return 1\n"
    "      REPLY+=$c\n"
    "    done\n"
    "    return 1\n"
    "  }\n"
    "  __rextty_edit() {\n"
    "    builtin local from to cursor count text= REPLY\n"
    "    __rextty_number && from=$REPLY && __rextty_number && to=$REPLY && __rextty_number && cursor=$REPLY &&\n"
    "      __rextty_number && count=$REPLY || return\n"
    "    if (( count > 0 )); then\n"
    "      builtin read -k $count -t 1 text && (( $#text == count )) || return\n"
    "    fi\n"
    "    (( from <= to && to <= $#BUFFER )) || return\n"
    "    builtin local before=$BUFFER\n"
    "    BUFFER=${BUFFER[1,from]}$text${BUFFER[to+1,-1]}\n"
    "    (( cursor <= $#BUFFER )) || cursor=$#BUFFER\n"
    "    CURSOR=$cursor\n"
    "    [[ $BUFFER == \"$before\" ]] || __rextty_suggest\n"
    "  }\n"
    "  # The line changed: what zsh-autosuggestions suggested for it goes, and it suggests again. (It does so itself after\n"
    "  # the widgets it wraps, but it leaves out those whose name begins with _, as ours.)\n"
    "  __rextty_suggest() {\n"
    "    POSTDISPLAY=\n"
    "    (( ${+widgets[autosuggest-clear]} && ${+widgets[autosuggest-fetch]} )) || return 0\n"
    "    zle autosuggest-clear\n"
    "    (( $#BUFFER && ! ${+_ZSH_AUTOSUGGEST_DISABLED} )) || return 0\n"
    "    [[ -z ${ZSH_AUTOSUGGEST_BUFFER_MAX_SIZE-} ]] || (( $#BUFFER <= ZSH_AUTOSUGGEST_BUFFER_MAX_SIZE )) || return 0\n"
    "    zle autosuggest-fetch\n"
    "  }\n"
    "\n"
    "  # the first prompt, after your startup files: the hooks, ours last\n"
    "  __rextty_init() {\n"
    "    precmd_functions=(__rextty_title ${precmd_functions:#__rextty_init} __rextty_precmd)\n"
    "    builtin typeset -ga preexec_functions\n"
    "    preexec_functions+=(__rextty_preexec)\n"
    "    builtin autoload -Uz add-zle-hook-widget && add-zle-hook-widget line-pre-redraw __rextty_line\n"
    "    # (in a locale without UTF-8 zsh counts bytes, and rextty characters: no changes in one step)\n"
    "    builtin local character=é\n"
    "    builtin typeset -g __rextty_edit_mark=\n"
    "    (( $#character == 1 )) && __rextty_edit_mark=$'%{\\e]7701;E\\a%}'\n"
    "    zle -N __rextty_edit\n"
    "    builtin local keymap\n"
    "    for keymap in emacs viins vicmd; do\n"
    "      builtin bindkey -M $keymap '\\e[7701~' __rextty_edit\n"
    "    done\n"
    "    __rextty_precmd\n"
    "  }\n"
    "  builtin typeset -ga precmd_functions\n"
    "  precmd_functions+=(__rextty_init)\n"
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

// rextty's zsh startup folder (data folder's zsh/, its .zshenv the integration): its path in out
static bool shell_zsh_dir(char *out, u64 n)
{
    char file[600];
    if (!data_file_write("zsh/.zshenv", shell_zsh_script, sizeof shell_zsh_script - 1, file, sizeof file))
    {
        return false;
    }
    snprintf(out, n, "%.*s", (s32)(strrchr(file, '/') - file), file);
    return true;
}

// the shell's name, without its folder
static const char *shell_name(void)
{
    const char *shell = shell_effective(), *slash = strrchr(shell, '/');
    return slash ? slash + 1 : shell;
}

// Whether a new shell is zsh with rextty's integration (not when it is off, or the server is on another computer:
// the folder is here); rextty's folder in dir.
static bool shell_zsh_rc(char *dir, u64 n)
{
    return app.opt.shell_integration && address_is_local(&app.rex.address) && !strcmp(shell_name(), "zsh") &&
           shell_zsh_dir(dir, n);
}

// what /bin/sh runs to start zsh with rextty's integration after something else (shell_launch), as JSON strings each
// after a comma: sh puts the user's ZDOTDIR aside (the integration puts it back) and points ZDOTDIR at rextty's folder
static void shell_zsh_arguments(Buffer *b, const char *dir)
{
    const char *sh = shell_effective();
    buffer_append_text(b, ",\"-c\",");
    json_quote_str(b, "if [ -n \"${ZDOTDIR+set}\" ]; then export REXTTY_ZSH_ZDOTDIR=\"$ZDOTDIR\"; fi; "
                      "export ZDOTDIR=\"$1\"; exec \"$0\" -l -i");
    buffer_append_byte(b, ',');
    json_quote_str(b, sh[0] == '/' ? sh : "zsh");
    buffer_append_byte(b, ',');
    json_quote_str(b, dir);
}

// Bash doesn't mark its prompt, so when a pane is resized it redraws the prompt over re-wrapped lines and smears it.
// As Ghostty does for the bash it starts, rextty's starts with a script that marks the prompt (OSC 133), so the
// terminal clears it first.
static bool shell_bash_rc(char *rc, u64 n)
{
    return app.opt.shell_integration && address_is_local(&app.rex.address) && // (the script is a file here)
           !strcmp(shell_name(), "bash") && shell_bash_rcfile(rc, n);
}

// what a shell block runs when it starts something first (a saved session's
// scrollback, then the shell): the shell's argv, each a JSON string after a comma,
// and the name to run it as ("-zsh": a login shell, as Rex starts one)
static void shell_launch(Buffer *b, char *argv0, u64 n)
{
    const char *sh = shell_effective(), *base = shell_name();
    char rc[600];
    if (!*sh)
    {
        sh = "/bin/sh", base = "sh";
    }
    if (shell_zsh_rc(rc, sizeof rc))
    {
        snprintf(argv0, n, "sh");
        buffer_append_text(b, ",\"/bin/sh\"");
        shell_zsh_arguments(b, rc);
        return;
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

// The options that Rex keeps for when it brings a session back (after a restart of the computer, say): then it starts
// the shell without its command, and without these it would be the account's shell. They are the configured shell, and
// zsh's integration, which is a variable of its environment. comma: after one; true if anything was written.
static bool shell_kept_options(Buffer *b, bool comma)
{
    char dir[600];
    if (app.opt.shell[0])
    {
        buffer_append_text(b, comma ? ",\"shell\":" : "\"shell\":");
        json_quote_str(b, app.opt.shell);
        comma = true;
    }
    if (shell_zsh_rc(dir, sizeof dir))
    { // (the user's ZDOTDIR is put aside, for the integration to put back; null: none, whatever the server's has)
        const char *own = getenv("ZDOTDIR");
        buffer_append_text(b, comma ? ",\"env\":{\"ZDOTDIR\":" : "\"env\":{\"ZDOTDIR\":");
        json_quote_str(b, dir);
        buffer_append_text(b, ",\"REXTTY_ZSH_ZDOTDIR\":");
        own ? json_quote_str(b, own) : buffer_append_text(b, "null");
        buffer_append_byte(b, '}');
        comma = true;
    }
    return comma;
}

// a new shell's options: the configured shell (bash or zsh with prompt marks)
static void shell_options(Buffer *b, bool comma)
{
    char rc[600];
    comma = shell_kept_options(b, comma);
    if (shell_bash_rc(rc, sizeof rc))
    {
        const char *sh = shell_effective();
        buffer_append_text(b, comma ? ",\"login\":false,\"command\":[" : "\"login\":false,\"command\":[");
        json_quote_str(b, sh[0] == '/' ? sh : "bash");
        buffer_append_text(b, ",\"--rcfile\",");
        json_quote_str(b, rc);
        buffer_append_text(b, ",\"-i\"]");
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
        bool comma = shell_kept_options(b, b->len > start);
        buffer_append_text(b, comma ? ",\"command\":[\"/bin/sh\",\"-c\"," : "\"command\":[\"/bin/sh\",\"-c\",");
        json_quote_str(b, program);
        buffer_append_byte(b, ']');
    }
    else
    {
        shell_options(b, b->len > start);
    }
    buffer_append_text(b, "}}");
}

typedef struct
{
    char session_id[96], before_tab[96];
} NewTab;

// a new tab is made: before the tab it was meant to go before (Rex puts a new one last), in the session it was made in
static void shell_on_new_tab(void *context, const Json *payload, const Json *error)
{
    const char *id = error ? NULL : json_get_str(payload, "window_id", NULL);
    if (!id)
    {
        return;
    }
    const NewTab *tab = context;
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, tab->session_id);
    json_kv(&b, "window_id", id);
    json_kv(&b, "before_window_id", tab->before_tab);
    buffer_append_byte(&b, '}');
    rex_call(&app.rex, "session.move_window", (char *)b.p, NULL);
    buffer_free(&b);
}

// session.new_window with these members, its place before a tab (NULL: last)
static void shell_new_tab(const char *members, const char *before_tab)
{
    NewTab tab = {0};
    copy_text(tab.session_id, sizeof tab.session_id, app.session_id);
    copy_text(tab.before_tab, sizeof tab.before_tab, before_tab ? before_tab : "");
    session_call_with("session.new_window", members, before_tab ? shell_on_new_tab : NULL, &tab, sizeof tab);
}

// a new shell (tab or split) starts in the focused pane's directory: the
// one its shell reported (OSC 7), else its foreground program's, from Rex
static void shell_send_new(const char *method, const char *extra, const char *cwd, const char *program,
                           const char *before_tab, const char *in_place_of)
{
    Buffer b = {0};
    buffer_append_text(&b, extra);
    if (*extra)
    {
        buffer_append_byte(&b, ',');
    }
    buffer_append_text(&b, "\"layout\":{\"block\":");
    Buffer returning = {0};
    const char *place = in_place_of ? view_buffer_of(in_place_of) : "";
    place += strlen(place) - MIN(strlen(place), SHELL_PLACE_ID);
    // (it goes in a command of sh, and the server chose it)
    bool is_plain =
        *place && !place[strspn(place, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_:")];
    if (is_plain && program && *program)
    { // when the program ends, it says so before its window closes, and the buffer that was there takes it again
      // (set -m: it is the terminal's foreground program, by which Rex knows it, not sh; 145 to 148: ctrl+z, with
      // nothing to go back to, goes on)
        buffer_printf(&returning,
                      "set -m; trap : INT\n%s\ns=$?; while [ $s -ge 145 ] && [ $s -le 148 ]; do fg >/dev/null; s=$?; "
                      "done; printf "
                      "'\\033]7701;Q=%s;%%d\\007' $s; sleep 1; exit $s",
                      program, place);
        buffer_append_byte(&returning, 0);
        program = (char *)returning.p;
    }
    shell_block(&b, cwd, program);
    buffer_free(&returning);
    buffer_append_byte(&b, '}');
    view_change_begin();
    before_tab && *before_tab ? shell_new_tab((char *)b.p, before_tab) : session_call(method, (char *)b.p);
    if (in_place_of && *in_place_of)
    { // (made beside it, so it has the whole of its place once that one leaves)
        hidden_take_out(in_place_of);
    }
    view_change_end();
    buffer_free(&b);
}

static void shell_on_place_back(const Pane *pane, const u8 *mark, u64 size)
{
    u64 end = SHELL_PLACE_ID + 1;
    s32 code = 0;
    for (; end < size && isdigit(mark[end]); end++)
    {
        code = MIN(code * 10 + (mark[end] - '0'), 255);
    }
    if (end < size && mark[SHELL_PLACE_ID] == ';' && mark[end] == 0x07 && !pane->kept && !pane_is_second(pane))
    {
        app.ended_gen = pane->gen;
        app.ended_code = code;
        snprintf(app.ended_for, sizeof app.ended_for, "%.*s", SHELL_PLACE_ID, (const char *)mark);
    }
}

static void shell_give_place_back(void)
{
    const Pane *ended = pane_focused();
    if (!app.ended_gen)
    {
        return;
    }
    bool here = ended && ended->gen == app.ended_gen;
    app.ended_gen = 0;
    for (s32 i = 0; i < app.pane_count && here; i++) // (out of sight: its window just closes)
    {
        Pane *back = app.panes[i];
        u64 length = strlen(back->buffer_id);
        if (length < SHELL_PLACE_ID || strcmp(back->buffer_id + length - SHELL_PLACE_ID, app.ended_for) != 0)
        {
            continue;
        }
        // (NORMAL mode where it was, if it was left in it)
        s32 mode = back->normal_kept ? MODE_NORMAL : MODE_TERMINAL;
        if (mode != app.mode)
        {
            mode_set(mode);
        }
        view_show(back->buffer_id);
        if (app.ended_code && app.ended_code != 128 + SIGINT)
        { // (what it printed about it goes with its window; <C-c> is no news)
            notify(true, app.ended_code == 127 ? "no such program (exit code %d)" : "it ended with exit code %d",
                   app.ended_code);
        }
        return;
    }
}

typedef struct
{
    char method[48];
    char session_id[96]; // (asked in this session: its anchor means nothing in another)
    char extra[800];
    char program[1024];
    char before_tab[96];
    char in_place_of[96];
} NewShell;
_Static_assert(sizeof(NewShell) <= REX_CONTEXT_SIZE, "a new shell waits for its folder in a request");

static void shell_on_process_cwd(void *context, const Json *payload, const Json *error)
{
    NewShell *n = context;
    const char *cwd = error ? NULL : json_get_str(json_get(payload, "foreground"), "cwd", NULL);
    if (!strcmp(n->session_id, app.session_id))
    {
        shell_send_new(n->method, n->extra, cwd, n->program, n->before_tab, n->in_place_of);
    }
}

static void shell_new(const char *method, const char *extra, const char *program, const char *before_tab,
                      const char *in_place_of)
{
    char cwd[4096];
    pane_cwd(pane_focused(), cwd, sizeof cwd);
    if (cwd[0] || !app.focused[0])
    {
        shell_send_new(method, extra, cwd, program, before_tab, in_place_of);
        return;
    }
    NewShell n = {0};
    if (strlen(extra) >= sizeof n.extra || (program && strlen(program) >= sizeof n.program))
    {
        // (too long to wait with: in the server's directory)
        shell_send_new(method, extra, NULL, program, before_tab, in_place_of);
        return;
    }
    copy_text(n.program, sizeof n.program, program ? program : "");
    copy_text(n.before_tab, sizeof n.before_tab, before_tab ? before_tab : "");
    copy_text(n.in_place_of, sizeof n.in_place_of, in_place_of ? in_place_of : "");
    copy_text(n.method, sizeof n.method, method);
    copy_text(n.session_id, sizeof n.session_id, app.session_id);
    copy_text(n.extra, sizeof n.extra, extra);
    pane_block_method_with(app.focused_buffer, "process", "{}", shell_on_process_cwd, &n, sizeof n);
}
