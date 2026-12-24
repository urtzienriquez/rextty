// The ":" command line, with completion: commands, their arguments, actions, and Lua's names after :lua.

static s32 command_mode(Args *a)
{
    const char *which = command_arg(a, 1);
    if (which && (!strcmp(which, "terminal") || !strcmp(which, "t")))
    {
        mode_set(MODE_TERMINAL);
        return 0;
    }
    if (!which || (strcmp(which, "normal") != 0 && strcmp(which, "n") != 0))
    {
        fail("mode: normal or terminal");
        return -1;
    }
    // a key typed in a Neovim that's in a mode of its own (its terminal, insert...):
    // the key is Neovim's, to leave that mode; pressed again, it's rextty's
    if (app.mode == MODE_TERMINAL && app_key_held() && nvim_focused_busy() && app_pass_key())
    {
        return 0;
    }
    if (mode_trip_on())
    {
        mode_trip_stay(); // (asked for in a trip of one command: NORMAL stays)
        return 0;
    }
    mode_set(MODE_NORMAL);
    return 0;
}

// :normal KEYS: the keys as typed in NORMAL mode, then back to the mode it was in, as Neovim's :normal (with !, what is
// mapped doesn't count: each key has its built-in meaning); what they
// leave unfinished (a count, half a sequence) is ended as by <Esc>. With no keys: the keys typed next, for one
// command (Vim's insert-mode ctrl+o); again during it, back to TERMINAL at once; in NORMAL mode, nothing.
static s32 command_normal(Args *a)
{
    if (!a->rest || !*a->rest)
    {
        if (mode_trip_on())
        {
            mode_set(MODE_TERMINAL);
        }
        else
        {
            mode_trip_start();
        }
        return 0;
    }
    s32 was = app.mode;
    if (was != MODE_NORMAL)
    {
        mode_set(MODE_NORMAL); // (already there: not again, which would be an Esc)
    }
    s32 result = key_feed(a->rest, strlen(a->rest), a->bang ? INT32_MAX : 0);
    if (keymap_waiting() || normal_busy())
    {
        key_feed("<Esc>", 5, INT32_MAX);
    }
    if (was != MODE_NORMAL && app.mode == MODE_NORMAL)
    {
        mode_set(was);
    }
    return result;
}

// NORMAL mode's search through the pane's text (backward: ?, from the newest line up)
static s32 command_search(Args *a)
{
    const char *which = command_arg(a, 1);
    bool again = which && (!strcmp(which, "next") || !strcmp(which, "previous"));
    if (which && !again && strcmp(which, "backward") != 0 && strcmp(which, "forward") != 0)
    {
        fail("search: forward, backward, next or previous");
        return -1;
    }
    if (app.mode != MODE_NORMAL)
    {
        mode_set(MODE_NORMAL); // (not when in it: NORMAL again is Esc, which could leave it or drop the selection)
    }
    if (normal_active() && again)
    { // the next match of the last search, or the one before (n and N)
        normal_run_named(!strcmp(which, "next") ? "search-next" : "search-previous");
    }
    else if (normal_active())
    {
        normal_search_start(which && !strcmp(which, "backward"));
    }
    return 0;
}

static s32 command_normalcommands(Args *a)
{
    Buffer b = {0};
    s32 wn = 4;
    for (s32 i = 0; i < NCMDS; i++)
    {
        wn = MAX(wn, screen_text_columns(normal_commands[i].name));
    }
    for (s32 i = 0; i < NCMDS; i++)
    {
        draw_text_cell(&b, normal_commands[i].name, MIN(wn, 30));
        buffer_printf(&b, "  %s\n", normal_commands[i].desc);
    }
    PickerOptions o = {.prompt = "normal command ", .note = "a mapping runs one as <Plug>(name)", .keep_order = true};
    s32 r = ui_pick_text((char *)b.p, b.len, &o, NULL, NULL, 0);
    buffer_free(&b);
    return r;
}

static s32 command_lua(Args *a)
{
    return config_run(a->rest ? a->rest : "");
}

static s32 command_echo(Args *a)
{
    if (!a->rest)
    { // (nothing: the message shown goes, as Neovim's :echo clears it)
        app.message[0] = 0, app.message_agent = 0, app.bar_dirty = true;
        return 0;
    }
    notify(false, "%s", a->rest);
    return 0;
}

static s32 command_action(Args *a)
{
    if (!a->rest)
    {
        fail("action: NAME [ARGS]");
        return -1;
    }
    return action_line(a->rest);
}

static s32 command_commands(Args *a);

// Every command: its name, its function, the words its first argument takes (for completion:
// words, or @session @pane @hidden @saved @tab @action @option @theme @help @lesson for the names of those; :set
// completes its own, in command_complete), and its help, "ARGS what it does". Names are the object and the verb fused,
// as in Neovim (CLAUDE.md, The API).
typedef struct
{
    const char *name;
    CmdFn run;
    const char *words;
    const char *help;
} Command;

// the commands that take a count before the name (:3tabnext, and a key's: 3gt), as Neovim's that take a range
static bool command_takes_count(const char *name)
{
    return text_list_has("tabnew tabnext tabprevious tabmove tabclose tabonly resize vertical buffer bnext bprevious",
                         name);
}

// clang-format off
static const Command commands[] = {
    // rextty itself
    {"detach",          command_detach,          NULL,                                 "leave the session running and quit"},
    {"serverstop",      command_serverstop,      NULL,                                 "close every session and stop the Rex server (! skips the question)"},
    {"redraw",          command_redraw,          NULL,                                 "draw the screen again, and clear this buffer's done or failed mark"},
    {"reload",          command_reload,          NULL,                                 "run init.lua again (Rex's too)"},
    {"lua",             command_lua,             NULL,                                 "CODE run Lua"},
    {"echo",            command_echo,            NULL,                                 "[TEXT] show a message (none: clear the one shown)"},
    {"messages",        command_messages,        "clear",                              "[clear] the messages so far, the last first (clear: forget them)"},
    {"open",            command_open,            NULL,                                 "URL open a link (or a file) in the desktop's app for it"},
    {"help",            command_help,            "@help",                              "[TOPIC] the help for a topic: a command (:tabnew), option ('leader'), key, Lua function"},
    {"tutor",           command_tutor,           "@lesson",                            "[LESSON] learn rextty by doing: lessons beside a shell, in a session of their own"},
    {"action",          command_action,          "@action",                            "NAME [ARGS] perform an action (pane.split direction=down)"},
    {"undo",            command_undo,            NULL,                                 "bring back what you closed or hid last, its programs still running"},
    {"historyback",     command_historyback,     NULL,                                 "go back to the window you were in (in any session)"},
    {"historyforward",  command_historyforward,  NULL,                                 "return to where historyback left"},
    {"marks",           command_marks,           NULL,                                 "this buffer's marks and the global ones (m), to go to one"},
    {"markdelete",      command_markdelete,      NULL,                                 "MARKS delete marks: letters and ranges (a b, a-d, A)"},
    {"jumps",           command_jumps,           NULL,                                 "the jump list (<C-o> and <C-i>), to go to a place on it"},
    {"jumpclear",       command_jumpclear,       NULL,                                 "empty the jump list"},
    {"mode",            command_mode,            "normal terminal",                    "normal|terminal NORMAL: rextty's keys and the buffer's text; TERMINAL: keys go to the program"},
    {"set",             command_set,             "@option",                            "[NAME? NAME=VALUE NAME noNAME] show or set options, as Neovim's (none: list them)"},
    {"normal",          command_normal,          NULL,                                 "[KEYS] run keys as typed in NORMAL mode (<leader>ff, 3k), then back (! as if none were mapped); none: one command typed next"},
    {"search",          command_search,          "backward forward next previous",     "[backward|next|previous] search the buffer's text (NORMAL mode); next, previous: the last search's next match, or the one before"},
    // keys, as Neovim's :map and its family (the letter: the mode; with nore, the keys aren't mapped again)
    {"map",             command_map,             NULL,                                 "[LHS RHS] map keys to keys in NORMAL mode, selecting and after an operator (none: list them)"},
    {"nmap",            command_map,             NULL,                                 "[LHS RHS] the same, in NORMAL mode"},
    {"vmap",            command_map,             NULL,                                 "[LHS RHS] the same, while selecting"},
    {"xmap",            command_map,             NULL,                                 "[LHS RHS] the same, while selecting"},
    {"omap",            command_map,             NULL,                                 "[LHS RHS] the same, after an operator"},
    {"tmap",            command_map,             NULL,                                 "[LHS RHS] the same, in TERMINAL mode"},
    {"noremap",         command_map,             NULL,                                 "[LHS RHS] as :map, and RHS has its keys' built-in meaning"},
    {"nnoremap",        command_map,             NULL,                                 "[LHS RHS] as :nmap, and RHS has its keys' built-in meaning"},
    {"vnoremap",        command_map,             NULL,                                 "[LHS RHS] as :vmap, and RHS has its keys' built-in meaning"},
    {"xnoremap",        command_map,             NULL,                                 "[LHS RHS] as :xmap, and RHS has its keys' built-in meaning"},
    {"onoremap",        command_map,             NULL,                                 "[LHS RHS] as :omap, and RHS has its keys' built-in meaning"},
    {"tnoremap",        command_map,             NULL,                                 "[LHS RHS] as :tmap, and RHS has its keys' built-in meaning"},
    {"unmap",           command_unmap,           NULL,                                 "LHS remove a mapping of :map's modes"},
    {"nunmap",          command_unmap,           NULL,                                 "LHS remove a mapping of NORMAL mode, or a default key"},
    {"vunmap",          command_unmap,           NULL,                                 "LHS the same, while selecting"},
    {"xunmap",          command_unmap,           NULL,                                 "LHS the same, while selecting"},
    {"ounmap",          command_unmap,           NULL,                                 "LHS the same, after an operator"},
    {"tunmap",          command_unmap,           NULL,                                 "LHS the same, in TERMINAL mode"},
    // lists to choose from
    {"keys",            command_keys,            NULL,                                 "what every key does, and where it comes from"},
    {"commands",        command_commands,        NULL,                                 "the commands, with their keys (enter: type one)"},
    {"sessions",        command_sessions,        NULL,                                 "the sessions, to switch to one (ctrl-x closes it, ctrl-r renames it)"},
    {"clients",         command_clients,         NULL,                                 "the Rex server's clients (other rextty, rex, apps, phones), to go to one's session"},
    {"servers",         command_servers,         NULL,                                 "this machine's Rex server and those of `rex hosts`, to attach to one"},
    {"normalcommands",  command_normalcommands,  NULL,                                 "what NORMAL mode's text keys can do"},
    {"activity",        command_activity,        NULL,                                 "what programs are doing, in every session"},
    {"activitynext",    command_activitynext,    NULL,                                 "go to the next agent that needs you, in every session"},
    {"activityprevious", command_activityprevious, NULL,                               "go to the previous agent that needs you, in every session"},
    {"resumes",         command_resumes,         NULL,                                 "what Rex would start again here after a restart"},
    {"themes",          command_themes,          NULL,                                 "the themes, each shown as you move to it (enter keeps it)"},
    {"buffers",        command_buffers,         NULL,                                 "the session's buffers, hidden ones too, to show one here (:ls)"},
    {"allbuffers",      command_allbuffers,      NULL,                                 "the buffers of every session, to go to one"},
    {"buffer",         command_buffer,          "@buffer",                            "N|NAME|# show a buffer in this window (:ls lists them)"},
    {"ports",           command_ports,           NULL,                                 "the ports the tab's programs listen on (enter opens it)"},
    {"floats",          command_floats,          NULL,                                 "the tab's floating windows, to bring one back (ctrl-x minimizes it)"},
    // sessions
    {"session",         command_session,         "@session #",                         "NAME|# switch to a session (#: the one shown before)"},
    {"server",          command_server,          "@server",                            "[SERVER] attach to another Rex server: a label of `rex hosts` or an address (none: say which)"},
    {"sessionnew",      command_sessionnew,      NULL,                                 "[NAME] create a session and switch to it"},
    {"sessionnext",     command_sessionnext,     NULL,                                 "switch to the next session"},
    {"sessionprevious", command_sessionprevious, NULL,                                 "switch to the previous session"},
    {"sessionrename",   command_sessionrename,   NULL,                                 "[NAME] rename this session"},
    {"sessionclose",    command_sessionclose,    "@session",                           "[NAME] end a session and its programs (! skips the question)"},
    {"sessionsave",     command_sessionsave,     "@saved",                             "[NAME] save this session to disk, to restore it any time later (! replaces another session's save without asking)"},
    {"sessionrestore",  command_sessionrestore,  "@saved",                             "[NAME] bring back a saved session, or show it if open (none: choose one; ! a copy)"},
    {"sessiondelete",   command_sessiondelete,   "@saved",                             "NAME delete a saved session (! skips the question)"},
    // tabs
    {"tabs",            command_tabs,            NULL,                                 "the tabs, to go to one (as Neovim's :tabs)"},
    {"tabnew",          command_tabnew,          NULL,                                 "[LABEL] open a tab after this one (:0tabnew first, :$tabnew last, :Ntabnew after tab N)"},
    {"tab",             command_tab,             "split",                              "split a new tab with a window on this buffer"},
    {"tabnext",         command_tabnext,         "@tab $ #",                           "[N|+N|-N|$|#] go to the next tab (after the last: the first), or to that tab (:Ntabnext)"},
    {"tabprevious",     command_tabprevious,     NULL,                                 "[N] go N tabs back (before the first: the last)"},
    {"tabfirst",        command_tabfirst,        NULL,                                 "go to the first tab"},
    {"tablast",         command_tablast,         NULL,                                 "go to the last tab"},
    {"tabrename",       command_tabrename,       NULL,                                 "[NAME] rename this tab"},
    {"tabmute",         command_tabmute,         NULL,                                 "mute this tab: no bells, marks or notifications (again: unmute)"},
    {"tabunread",       command_tabunread,       NULL,                                 "mark this tab unread: • until it is shown again"},
    {"tabmove",         command_tabmove,         "backward forward $",                 "[N|+N|-N|#|$|backward|forward] move the tab after tab N (0: first), N places, or last"},
    {"tabtosession",    command_tabtosession,    "@session next previous",             "[next|previous|NAME] move the tab to another session"},
    {"tabclose",        command_tabclose,        "@tab $ #",                           "[N|+N|-N|$|#] close this tab, or that one (its buffers keep running)"},
    {"tabonly",         command_tabonly,         "@tab $ #",                           "[N|+N|-N|$|#] close every other tab (but that one)"},
    // windows
    {"split",          command_split,           "down up right left auto",            "[down|up|right|left|auto] [PROGRAM] a second window on this buffer (with a program: a new buffer that runs it)"},
    {"vsplit",         command_vsplit,          "right left down up auto",            "[right|left|down|up|auto] [PROGRAM] the same, side by side"},
    {"new",            command_new,             "down up right left auto",            "[down|up|right|left|auto] [PROGRAM] a new window with a new shell, or the program"},
    {"vnew",           command_vnew,            "right left down up auto",            "[right|left|down|up|auto] [PROGRAM] the same, side by side"},
    {"close",          command_close,           NULL,                                 "close the window; its buffer keeps running, hidden if no other window shows it ('hidden')"},
    {"quit",           command_close,           NULL,                                 "the same as :close (:detach leaves rextty)"},
    {"only",           command_only,            NULL,                                 "close every other window in the tab"},
    {"vertical",       command_vertical,        "resize split new",                   "resize [+|-]N|split|new the command for the width: columns, or side by side"},
    {"resize",         command_resize,          "left down up right",                 "left|down|up|right [N], or [+|-]N move the window's border; or make it N rows, or N taller or shorter"},
    {"windowfocus",    command_windowfocus,     "left down up right next previous # first last","left|down|up|right|next|previous|#|first|last focus another window (#: the one focused before)"},
    {"windownavigate", command_windownavigate,  "left down up right",                 "left|down|up|right like windowfocus, but Neovim's own windows first"},
    {"windowswap",     command_windowswap,      "left down up right",                 "[left|down|up|right] swap the window with its neighbour (none: the next in its row or column)"},
    {"windowmove",     command_windowmove,      "left down up right",                 "left|down|up|right move the window to that edge of the tab, at its full height or width"},
    {"windowtotab",    command_windowtotab,     "new",                                "[new] move the window to another tab, or to a new one"},
    {"windowzoom",     command_windowzoom,      NULL,                                 "zoom the window (again to undo)"},
    {"windowbalance",  command_windowbalance,   NULL,                                 "share the space evenly between the windows"},
    {"windowfloat",    command_windowfloat,     NULL,                                 "float the window, or put a float back in the layout"},
    {"windowscroll",   command_windowscroll,    "pageup pagedown top bottom prompt",  "N|pageup|pagedown|top|bottom|prompt next|prompt previous scroll the window (prompt: to the shell's prompt, in NORMAL mode)"},
    // buffers
    {"edit",           command_edit,            NULL,                                 "[FILE[:LINE]] open a file in your editor, in this window (none: the one under the cursor)"},
    {"sfind",          command_sfind,           NULL,                                 "[FILE[:LINE]] open a file in your editor, in a split (none: the one under the cursor)"},
    {"terminal",       command_terminal,        NULL,                                 "[PROGRAM] a new shell in this window, or the program (the buffer it showed is hidden)"},
    {"bnext",          command_bnext,           NULL,                                 "show the next buffer in this window"},
    {"bprevious",      command_bprevious,       NULL,                                 "show the previous buffer in this window"},
    {"sbuffer",        command_sbuffer,         "right left down up @buffer",         "[right|left|down|up] [BUFFER] show a buffer in a split (none: the one hidden last)"},
    {"bdelete",        command_bdelete,         "@buffer",                            "[BUFFER] end the buffer and its program, and close its windows (a hidden one running a program: ! skips the question)"},
    {"bufferrename",   command_bufferrename,    NULL,                                 "[NAME] name this buffer (empty: give back its own name)"},
    {"buffertosession",command_buffertosession, "@session next previous",             "[next|previous|NAME] move the buffer to another session, in a tab of its own"},
    {"buffersend",     command_buffersend,      NULL,                                 "[TEXT] type text into the buffer, keys in Neovim's notation (make<CR>, <C-c>, <leader>); none: the next key you press, as it is"},
    {"bufferclear",    command_bufferclear,     "@buffer",                            "[BUFFER] clear its screen and scrollback, keeping the line typed (not while a full-screen program runs)"},
    {"bufferreset",    command_bufferreset,     "@buffer",                            "[BUFFER] reset its terminal: its modes and colours as at the start, the screen cleared; the program keeps running"},
    // floats
    {"floatnew",        command_floatnew,        NULL,                                 "[PROGRAM] open a floating shell, or the program"},
    {"floatmove",       command_floatmove,       "left down up right",                 "left|down|up|right [N] move the float N cells"},
    {"floatresize",     command_floatresize,     "left down up right",                 "left|down|up|right [N] move the float's right or bottom edge N cells"},
    {"floatraise",      command_floatraise,      NULL,                                 "bring the float in front of the others"},
    {"floatlower",      command_floatlower,      NULL,                                 "put the float behind the others"},
    {"floatclose",      command_floatclose,      NULL,                                 "close the float (its buffers keep running)"},
    {"floatminimize",   command_floatminimize,   "all",                                "[all] minimize the float (all: every float), or bring the floats back"},
    // the theme
    {"theme",           command_theme,           "@theme",                             "[NAME] show a theme, for dark and light (none: say which is shown)"},
    // the font (in a window)
    {"fontincrease",    command_font,            NULL,                                 "make the text bigger (in a window)"},
    {"fontdecrease",    command_font,            NULL,                                 "make the text smaller (in a window)"},
    {"fontreset",       command_font,            NULL,                                 "the text at its configured size (in a window)"},
};
// clang-format on

static const Command *command_find(const char *name)
{
    for (u64 i = 0; i < array_count(commands); i++)
    {
        if (!strcmp(commands[i].name, name))
        {
            return &commands[i];
        }
    }
    return NULL;
}

// Neovim's short forms, for the commands it has by the same name: from the shortest on, a beginning of the name is
// that command even where others begin the same way (:tabn is :tabnext, though :tabnew begins so too)
static const struct
{
    const char *shortest, *name;
} command_short[] = {
    {"tabn", "tabnext"},  {"tabp", "tabprevious"}, {"tabfir", "tabfirst"}, {"tabl", "tablast"}, {"tabm", "tabmove"},
    {"tabc", "tabclose"}, {"tabo", "tabonly"},     {"ec", "echo"},         {"se", "set"},       {"norm", "normal"},
    {"redr", "redraw"},   {"mod", "mode"},         {"h", "help"},          {"u", "undo"},       {"b", "buffer"},
    {"bn", "bnext"},      {"bp", "bprevious"},     {"bd", "bdelete"},      {"sb", "sbuffer"},   {"sp", "split"},
    {"vs", "vsplit"},     {"vne", "vnew"},         {"clo", "close"},       {"on", "only"},      {"res", "resize"},
    {"e", "edit"},        {"sf", "sfind"},         {"mes", "messages"},    {"te", "terminal"},  {"q", "quit"},
    {"vert", "vertical"}, {"nm", "nmap"},          {"vm", "vmap"},         {"xm", "xmap"},      {"om", "omap"},
    {"tma", "tmap"},      {"no", "noremap"},       {"nn", "nnoremap"},     {"vn", "vnoremap"},  {"xn", "xnoremap"},
    {"ono", "onoremap"},  {"tno", "tnoremap"},     {"unm", "unmap"},       {"nun", "nunmap"},   {"vu", "vunmap"},
    {"xu", "xunmap"},     {"ou", "ounmap"},        {"tunma", "tunmap"},
};

// a name and the n letters typed: does it begin so?
static bool command_begins(const char *name, const char *typed, u64 n)
{
    return !strncmp(name, typed, n);
}

static s32 command_resolve(const char *typed, char *name, u64 size)
{
    typed = strcmp(typed, "ls") ? typed : "buffers"; // (Neovim's other name for it)
    copy_text(name, size, typed);
    u64 n = strlen(typed);
    if (!n || command_find(typed) || lua_api_user_command(typed))
    {
        return 0;
    }
    for (u64 i = 0; i < array_count(command_short); i++)
    {
        if (n >= strlen(command_short[i].shortest) && command_begins(command_short[i].name, typed, n))
        {
            copy_text(name, size, command_short[i].name);
            return 0;
        }
    }
    char found[64] = "", list[200] = "";
    s32 count = 0;
    u64 used = 0;
    for (s32 i = 0; i < (s32)array_count(commands) + app.user_command_count; i++)
    {
        const char *candidate =
            i < (s32)array_count(commands) ? commands[i].name : app.user_commands[i - (s32)array_count(commands)].name;
        if (!command_begins(candidate, typed, n))
        {
            continue;
        }
        if (++count == 1)
        {
            copy_text(found, sizeof found, candidate);
        }
        if (count <= 6 && used < sizeof list)
        {
            used += (u64)snprintf(list + used, sizeof list - used, "%s%s", count > 1 ? ", " : "", candidate);
        }
    }
    if (count > 1)
    {
        fail("%s: ambiguous: %s%s", typed, list, count > 6 ? ", ..." : "");
        return -1;
    }
    if (count == 1)
    {
        copy_text(name, size, found);
    }
    return 0;
}

// a command chosen from :commands: the command line, with its name
static void command_on_chosen(void *context, s32 index, const char *query, const char *key)
{
    const char *name = index < 0                            ? NULL
                       : index < (s32)array_count(commands) ? commands[index].name
                       : index - (s32)array_count(commands) < app.user_command_count
                           ? app.user_commands[index - array_count(commands)].name
                           : NULL;
    if (!name)
    {
        return;
    }
    char line[160];
    snprintf(line, sizeof line, "%s ", name);
    command_line(line);
}

// the open command line's context (its arena is the minibuffer's, released when it ends)
typedef struct
{
    Arena *arena;
    SessionInfo *sessions; // asked for once, when a completion needs them
    s32 session_count;
    bool loaded;
    PaneInfo *panes; // (the same: every pane of every session)
    s32 pane_count;
    bool panes_loaded;
    SavedInfo *saves; // (the same: each is a file to read)
    s32 save_count;
    bool saves_loaded;
    s32 op; // the operator it was opened after (y:): what the command selects is what that acts on
} CommandLine;

// the actions' names, with their titles (:action's completion): the client's, then the server's
static void command_complete_actions(void)
{
    const char *name, *title;
    for (s32 i = 0; action_next(&i, &name, &title);)
    {
        picker_complete_add(name, title);
    }
}

static u64 command_complete(void *context, const char *line, u64 cur)
{
    CommandLine *c = context;
    u64 lw = 0; // :lua CODE: Lua's own names
    while (line[lw] == ' ')
    {
        lw++;
    }
    if (!strncmp(line + lw, "lua ", 4) && cur >= lw + 4)
    {
        return lua_api_complete(line, cur);
    }
    u64 start = cur;
    while (start > 0 && line[start - 1] != ' ')
    {
        start--;
    }
    s32 word = 0; // which word the cursor is in
    for (u64 i = 0; i < start; i++)
    {
        if (line[i] != ' ' && (i + 1 == start || line[i + 1] == ' '))
        {
            word++;
        }
    }
    if (word == 0)
    {
        start += strspn(line + start, "$0123456789"); // (a count before the name: :3tabnext)
        start = MIN(start, cur);
        for (u64 i = 0; i < array_count(commands); i++)
        {
            picker_complete_add(commands[i].name, commands[i].help);
        }
        for (s32 i = 0; i < app.user_command_count; i++)
        {
            picker_complete_add(app.user_commands[i].name,
                                app.user_commands[i].desc ? app.user_commands[i].desc : "(Lua)");
        }
        return start;
    }
    char name[64];
    u64 a = 0;
    while (line[a] == ' ')
    {
        a++;
    }
    a += strspn(line + a, "$0123456789");
    u64 n = strcspn(line + a, " ");
    if (n >= sizeof name)
    {
        return start;
    }
    memcpy(name, line + a, n);
    name[n] = 0;
    if (n && name[n - 1] == '!')
    {
        name[n - 1] = 0;
    }
    char full[64];
    if (command_resolve(name, full, sizeof full))
    {
        clear_error(); // (an ambiguous one completes nothing)
    }
    const Command *command = command_find(full);
    if (command && command->run == command_set && word >= 1)
    { // every word: an option's name, or after its `=` its values
        const char *equals = memchr(line + start, '=', cur - start);
        if (equals)
        {
            char option[64];
            snprintf(option, sizeof option, "%.*s", (s32)(equals - line - (s64)start), line + start);
            options_complete_values(c->arena, option);
            return (u64)(equals - line) + 1;
        }
        options_complete(!strncmp(line + start, "no", MIN(cur - start, 2)));
        return start;
    }
    if (word != 1)
    {
        return start;
    }
    const char *spec = command ? command->words : NULL;
    for (const char *p = spec; p && *p;)
    {
        u64 len = strcspn(p, " ");
        char w[64];
        snprintf(w, sizeof w, "%.*s", (s32)MIN(len, sizeof w - 1), p);
        if (!strcmp(w, "@session"))
        {
            if (!c->loaded)
            {
                c->loaded = true;
                c->session_count = session_list(c->arena, &c->sessions);
                if (c->session_count < 0)
                {
                    c->session_count = 0;
                }
            }
            for (s32 i = 0; i < c->session_count; i++)
            {
                picker_complete_add(c->sessions[i].label,
                                    !strcmp(c->sessions[i].id, app.session_id) ? "(this one)" : "session");
            }
        }
        else if (!strcmp(w, "@buffer"))
        { // a buffer's name where it has one, else its number
            if (!c->panes_loaded)
            {
                c->panes_loaded = true;
                c->pane_count = MAX(target_pane_list(c->arena, app.session_id, &c->panes), 0);
                clear_error();
            }
            for (s32 i = 0; i < c->pane_count; i++)
            {
                const PaneInfo *info = &c->panes[i];
                char number[16], place[200], where[400];
                const char *program = title_get(info->block_id);
                snprintf(number, sizeof number, "%d", info->number);
                target_place(info, place, sizeof place);
                snprintf(where, sizeof where, "%-14.80s %s%s", program ? program : "", place,
                         strcmp(info->block_id, app.focused_buffer) ? "" : " (this one)");
                picker_complete_add(*info->name ? info->name : number, where);
            }
        }
        else if (!strcmp(w, "@saved"))
        {
            if (!c->saves_loaded)
            {
                c->saves_loaded = true;
                c->save_count = saved_list_marked(c->arena, &c->saves);
            }
            for (s32 i = 0; i < c->save_count; i++)
            {
                picker_complete_add(c->saves[i].name, c->saves[i].desc);
            }
        }
        else if (!strcmp(w, "@tab"))
        {
            for (s32 i = 0; i < app.tab_count; i++)
            {
                char num[16], label[160];
                snprintf(num, sizeof num, "%d", i + app.opt.tab_base_index);
                picker_complete_add(num, tab_name(&app.tabs[i], label, sizeof label));
            }
        }
        else if (!strcmp(w, "@action"))
        {
            command_complete_actions();
        }
        else if (!strcmp(w, "@help"))
        {
            help_complete();
        }
        else if (!strcmp(w, "@lesson"))
        {
            tutor_complete();
        }
        else if (!strcmp(w, "@server"))
        {
            servers_complete();
        }
        else if (!strcmp(w, "@theme"))
        {
            char **names;
            s32 count = theme_names(c->arena, &names);
            for (s32 i = 0; i < count; i++)
            {
                picker_complete_add(names[i], "theme");
            }
        }
        else
        {
            picker_complete_add(w, NULL);
        }
        p += len;
        while (*p == ' ')
        {
            p++;
        }
    }
    return start;
}

static void command_on_done(void *context, s32 idx, const char *text, const char *key)
{
    const CommandLine *line = context;
    if (text && *text)
    {
        if (command_run(text))
        {
            notify_failure(NULL);
        }
        normal_operator_apply(line->op);
    }
}

static void command_line(const char *initial)
{
    CommandLine c = {.arena = arena_create(4096), .op = normal_operator_take()};
    PickerOptions o = {.prompt = ":",
                       .input = true,
                       .initial = initial,
                       .complete = command_complete,
                       .history = "command",
                       .keys = {{"<CR>", "run it"}},
                       .arena = c.arena};
    picker_open(NULL, 0, &o, command_on_done, &c, sizeof c);
}

// a key bound to a command line, for :commands
typedef struct
{
    char *line, *keys;
} CommandKey;

static void command_key_add(Arena *arena, CommandKey **keys, s32 *count, s32 *capacity, const char *line,
                            const char *notation)
{
    for (s32 i = 0; i < *count; i++)
    {
        if (!strcmp((*keys)[i].line, line))
        {
            return;
        }
    }
    *arena_array_push(arena, *keys, *count, *capacity) =
        (CommandKey){arena_copy_text(arena, line), arena_copy_text(arena, notation)};
}

// the keys bound to command lines in NORMAL or TERMINAL mode (or both), the first key of each line: the user's first
static s32 command_bound_keys(Arena *arena, CommandKey **out)
{
    CommandKey *keys = NULL;
    s32 count = 0, capacity = 0;
    for (s32 i = 0; i < mapping_count(); i++)
    {
        const Mapping *mapping = mapping_at(i);
        Buffer line = {.arena = arena};
        if (!mapping->buffer_id[0] && mapping_command_line(mapping, &line))
        {
            char notation[160];
            keymap_notation(mapping->keys, mapping->key_count, notation, sizeof notation);
            command_key_add(arena, &keys, &count, &capacity, (char *)line.p, notation);
        }
    }
    for (s32 i = 0; i < keymap_count(); i++)
    {
        KeymapInfo k;
        Buffer line = {.arena = arena};
        if (keymap_get(i, &k) && k.ok && (!k.mode || !strcmp(k.mode, "normal") || !strcmp(k.mode, "terminal")) &&
            action_command_line(k.action, k.args, &line))
        {
            char notation[160];
            keymap_notation(k.key_list, k.key_count, notation, sizeof notation);
            command_key_add(arena, &keys, &count, &capacity, (char *)line.p, notation);
        }
    }
    *out = keys;
    return count;
}

// the keys that run a command: "<C-w>c", or with the words they give it, "<C-w>h (left), <C-w>j (down)"
static void command_keys_of(const char *name, const CommandKey *keys, s32 count, Buffer *out)
{
    u64 length = strlen(name);
    for (s32 i = 0; i < count; i++)
    {
        const char *line = keys[i].line;
        if (strncmp(line, name, length) || (line[length] && line[length] != ' '))
        {
            continue;
        }
        buffer_append_text(out, out->len ? ", " : "");
        buffer_append_text(out, keys[i].keys);
        if (line[length])
        {
            buffer_printf(out, " (%s)", line + length + 1);
        }
    }
}

static s32 command_commands(Args *a)
{
    ArenaTemp scratch = scratch_begin(NULL);
    CommandKey *bound;
    s32 bound_count = command_bound_keys(scratch.arena, &bound);
    s32 total = (s32)array_count(commands) + app.user_command_count;
    char **keys = arena_push_array(scratch.arena, char *, total);
    s32 width = 4, keys_width = 0;
    for (s32 i = 0; i < total; i++)
    {
        const char *name =
            i < (s32)array_count(commands) ? commands[i].name : app.user_commands[i - (s32)array_count(commands)].name;
        Buffer text = {.arena = scratch.arena};
        command_keys_of(name, bound, bound_count, &text);
        keys[i] = text.p ? (char *)text.p : "";
        width = MAX(width, screen_text_columns(name));
        keys_width = MAX(keys_width, screen_text_columns(keys[i]));
    }
    keys_width = MIN(keys_width, 28); // (the rest is in :keys)
    Buffer b = {0};
    for (s32 i = 0; i < total; i++)
    {
        bool builtin = i < (s32)array_count(commands);
        const UserCommand *user = builtin ? NULL : &app.user_commands[i - (s32)array_count(commands)];
        draw_text_cell(&b, builtin ? commands[i].name : user->name, width);
        buffer_append_text(&b, "  ");
        if (keys_width)
        {
            draw_text_cell(&b, keys[i], keys_width);
            buffer_append_text(&b, "  ");
        }
        for (const char *c = builtin ? commands[i].help : user->desc ? user->desc : "(Lua)"; *c; c++)
        {
            buffer_append_byte(&b, *c == '\n' ? ' ' : (u8)*c); // (a row each)
        }
        buffer_append_byte(&b, '\n');
    }
    scratch_end(scratch);
    PickerOptions o = {.prompt = "command ",
                       .keys = {{"<CR>", "type it on the command line"}}}; // (typed: the best matches first)
    s32 r = ui_pick_text((char *)b.p, b.len, &o, command_on_chosen, NULL, 0);
    buffer_free(&b);
    return r;
}

// split a line into words ("quoted" and 'quoted' words keep spaces)
static s32 command_tokenize(char *s, Args *a)
{
    a->argc = 0;
    while (*s && a->argc < MAX_ARGS)
    {
        while (*s == ' ' || *s == '\t')
        {
            s++;
        }
        if (!*s)
        {
            break;
        }
        char q = 0;
        if (*s == '"' || *s == '\'')
        {
            q = *s++;
        }
        a->argv[a->argc++] = s;
        char *o = s;
        while (*s && (q ? *s != q : (*s != ' ' && *s != '\t')))
        {
            if (*s == '\\' && q == '"' && s[1])
            {
                s++;
            }
            *o++ = *s++;
        }
        if (*s)
        {
            s++;
        }
        *o = 0;
    }
    return a->argc;
}

static s32 command_run(const char *line)
{
    clear_error();
    while (*line == ' ' || *line == ':')
    {
        line++;
    }
    if (!*line)
    {
        return 0;
    }
    bool has_count = *line == '$' || (*line >= '0' && *line <= '9');
    s32 count = 0;
    if (*line == '$')
    {
        count = COMMAND_COUNT_LAST, line++;
    }
    for (; *line >= '0' && *line <= '9'; line++)
    {
        count = MIN(count * 10 + (*line - '0'), 99999); // (as NORMAL mode's counts)
    }
    if (has_count && !*line)
    {
        fail("a count goes before a command (:3tabnext)");
        return -1;
    }
    // the text after the command name, verbatim (for NAME / TEXT / CODE)
    const char *rest = line + strcspn(line, " \t");
    rest += strspn(rest, " \t");
    ArenaTemp scratch = scratch_begin(NULL);
    char *copy = arena_copy_text(scratch.arena, line);
    Args a = {0};
    command_tokenize(copy, &a);
    a.rest = *rest ? rest : NULL;
    a.has_count = has_count, a.count = count;
    s32 r = -1;
    if (!a.argc)
    {
        scratch_end(scratch);
        return 0;
    }
    u64 nl = strlen(a.argv[0]);
    if (nl > 1 && a.argv[0][nl - 1] == '!')
    {
        a.argv[0][nl - 1] = 0;
        a.bang = true;
    }
    if (!a.argv[0][strspn(a.argv[0], "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")])
    { // a beginning of a name, :tabc (not an action's dotted name, nor Lua)
        char full[64];
        if (command_resolve(a.argv[0], full, sizeof full))
        {
            scratch_end(scratch);
            return -1;
        }
        a.argv[0] = arena_copy_text(scratch.arena, full);
    }
    if (strncmp(a.argv[0], "history", 7))
    { // (anything else ends a walk through the focus history: back, then forward, goes where back left)
        navigation_history_reset();
    }
    const UserCommand *user = lua_api_user_command(a.argv[0]);
    if (user)
    { // user commands first (they may override)
        if (has_count)
        {
            fail("%s: takes no count", a.argv[0]);
            scratch_end(scratch);
            return -1;
        }
        r = config_user_command(user->lua_ref, &a);
        scratch_end(scratch);
        return r;
    }
    const Command *command = command_find(a.argv[0]);
    if (command && has_count && !command_takes_count(command->name))
    { // (Neovim's E481)
        fail("%s: takes no count", command->name);
    }
    else if (command)
    {
        r = command->run(&a);
        if (!r)
        {
            tutor_note(command->name); // (an exercise may wait for it)
        }
        if (r && !error_names(command->name))
        { // every command's error starts with its name
            prefix_error("%s: ", command->name);
        }
    }
    else if (!strchr(a.argv[0], '.'))
    {
        fail("unknown command: %s", a.argv[0]);
    }
    else if (!a.argv[0][strspn(a.argv[0], "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")])
    { // (a dotted name: an action's, which : doesn't run; else most likely Lua)
        fail("unknown command: %s (an action runs with :action %s)", a.argv[0], a.argv[0]);
    }
    else
    {
        fail("unknown command: %s (Lua runs with :lua)", a.argv[0]);
    }
    scratch_end(scratch);
    return r;
}
