// Actions: the names Rex's keymap binds keys to, and how rextty and Rex ask each other for work. rextty
// performs Rex's client actions (with the names Rex for Mac uses, so one Rex init.lua works in every client),
// each by running one of its commands, and asks the server for the rest: actions from Rex's init.lua
// (rex.action) and the terminals' own (com.superlogical.terminal.reset). rextty's own keys reach it as
// rextty.cmd (a command line), rextty.cmdline and rextty.lua, which no other client may ask for. A user meets
// commands and Lua; actions only through :action, for what is Rex's. Other clients can ask rextty to perform
// Rex's actions too (rex do -C rextty).

struct ClientAction
{
    const char *name, *title, *category;
    const char *cmd; // the command it runs; {arg} or {arg|default} come from its arguments. NULL: special
    bool repeats;
};

// clang-format off
static const ClientAction actions[] = {
    // panes
    {"pane.split",                          "Split Pane",                              "Pane",    "new {direction|right}",       false},
    {"pane.split.right",                    "Split Pane Right",                        "Pane",    "new right",                   false},
    {"pane.split.left",                     "Split Pane Left",                         "Pane",    "new left",                    false},
    {"pane.split.down",                     "Split Pane Down",                         "Pane",    "new down",                    false},
    {"pane.split.up",                       "Split Pane Up",                           "Pane",    "new up",                      false},
    {"pane.split.auto",                     "Split Pane Best Fit",                     "Pane",    "new auto",                    false},
    {"pane.focus",                          "Focus Pane",                              "Pane",    "windowfocus {direction}",             true},
    {"pane.focus.left",                     "Focus Pane Left",                         "Pane",    "windowfocus left",                    true},
    {"pane.focus.right",                    "Focus Pane Right",                        "Pane",    "windowfocus right",                   true},
    {"pane.focus.up",                       "Focus Pane Up",                           "Pane",    "windowfocus up",                      true},
    {"pane.focus.down",                     "Focus Pane Down",                         "Pane",    "windowfocus down",                    true},
    {"pane.focus_next",                     "Focus Next Pane",                         "Pane",    "windowfocus next",                    true},
    {"pane.focus_previous",                 "Focus Previous Pane",                     "Pane",    "windowfocus previous",                true},
    {"pane.move",                           "Move Pane",                               "Pane",    "windowswap {direction}",              false},
    {"pane.move.left",                      "Move Pane Left",                          "Pane",    "windowswap left",                     false},
    {"pane.move.right",                     "Move Pane Right",                         "Pane",    "windowswap right",                    false},
    {"pane.move.up",                        "Move Pane Up",                            "Pane",    "windowswap up",                       false},
    {"pane.move.down",                      "Move Pane Down",                          "Pane",    "windowswap down",                     false},
    {"pane.move_to_tab",                    "Move Pane to Tab…",                       "Pane",    "windowtotab",                         false},
    {"pane.resize",                         "Resize Pane",                             "Pane",    "resize {direction} {amount|}",  true},
    {"pane.balance",                        "Balance Splits",                          "Pane",    "windowbalance",                       false},
    {"pane.zoom",                           "Zoom Pane",                               "Pane",    "windowzoom",                          false},
    {"pane.close",                          "Close Pane",                              "Pane",    "close",                         false},
    {"pane.close_others",                   "Close Other Panes",                       "Pane",    "only",                          false},
    {"pane.float",                          "Float Pane",                              "Pane",    "windowfloat",                         false},
    {"pane.new_floating",                   "New Floating Pane",                       "Pane",    "floatnew",                          false},
    {"pane.minimize_floating",              "Minimize Floating Window",                "Pane",    "floatminimize",                     false},
    {"pane.minimize_all_floating",          "Minimize Floating Windows",               "Pane",    "floatminimize all",                 false},
    {"pane.view_activity",                  "View Activity…",                          "Pane",    "activity",                          false},
    {"pane.send_key",                       "Send Key",                                "Pane",    "buffersend <{key}>",                  false},
    {"client.find.open",                    "Find…",                                   "Pane",    "search",                            false},
    {"client.find.next",                    "Find Next",                               "Pane",    "search next",                       true},
    {"client.find.previous",                "Find Previous",                           "Pane",    "search previous",                   true},
    {"client.prompt.previous",              "Jump to Previous Prompt",                 "Pane",    "windowscroll prompt previous",        true},
    {"client.prompt.next",                  "Jump to Next Prompt",                     "Pane",    "windowscroll prompt next",            true},
    // tabs
    {"client.tab.new",                      "New Tab",                                 "Tab",     "tabnew",                            false},
    {"client.tab.close",                    "Close Tab",                               "Tab",     "tabclose",                          false},
    {"client.tab.close_others",             "Close Other Tabs",                        "Tab",     "tabonly",                           false},
    {"client.tab.rename",                   "Rename Tab",                              "Tab",     "tabrename",                         false},
    {"client.tab.next",                     "Show Next Tab",                           "Tab",     "tabnext",                           true},
    {"client.tab.previous",                 "Show Previous Tab",                       "Tab",     "tabprevious",                       true},
    {"client.tab.goto",                     "Go to Tab",                               "Tab",     "tabnext {index}",                   false},
    {"client.tab.move",                     "Move Tab",                                "Tab",     "tabmove {direction}",               false},
    {"client.tab.move.backward",            "Move Tab Backward",                       "Tab",     "tabmove backward",                  false},
    {"client.tab.move.forward",             "Move Tab Forward",                        "Tab",     "tabmove forward",                   false},
    {"client.tab.move_to_next_session",     "Move Tab to Next Session",                "Tab",     "tabtosession next",                 false},
    {"client.tab.move_to_previous_session", "Move Tab to Previous Session",            "Tab",     "tabtosession previous",             false},
    {"client.tab.move_to_session",          "Move Tab to Session…",                    "Tab",     "tabtosession",                      false},
    {"client.tab.mute",                     "Mute Tab",                                "Tab",     "tabmute",                           false},
    {"client.tab.unread",                   "Mark as Unread",                          "Tab",     "tabunread",                         false},
    // the font
    {"client.font.increase",                "Zoom In",                                 "View",    "fontincrease",                      true},
    {"client.font.decrease",                "Zoom Out",                                "View",    "fontdecrease",                      true},
    {"client.font.reset",                   "Actual Size",                             "View",    "fontreset",                         true},
    {"client.theme.change",                 "Change Theme…",                           "View",    "themes",                            false},
    // sessions
    {"session.new",                         "New Session",                             "Session", "sessionnew",                        false},
    {"session.switch",                      "Change Session…",                         "Session", "sessions",                          false},
    {"session.select",                      "Go to Session",                           "Session", "session {session_id}",              false},
    {"session.next",                        "Next Session",                            "Session", "sessionnext",                       false},
    {"session.previous",                    "Previous Session",                        "Session", "sessionprevious",                   false},
    {"session.rename",                      "Rename Session",                          "Session", "sessionrename",                     false},
    {"session.close",                       "Close Session",                           "Session", "sessionclose",                      false},
    {"session.undo_close",                  "Undo Close",                              "Session", "undo",                              false},
    {"client.undo_close",                   "Undo Close",                              "Session", "undo",                              false},
    {"session.save",                        "Save Session",                            "Session", "sessionsave",                       false},
    {"session.restore",                     "Restore Saved Session…",                  "Session", "sessionrestore",                    false},
    // history and scrolling
    {"client.navigate.back",                "Navigate Back",                           "Pane",    "historyback",                       false},
    {"client.navigate.forward",             "Navigate Forward",                        "Pane",    "historyforward",                    false},
    {"client.scroll.lines",                 "Scroll by Lines",                         "Pane",    "windowscroll {count}",                true},
    {"client.scroll.page_up",               "Scroll Page Up",                          "Pane",    "windowscroll pageup",                 true},
    {"client.scroll.page_down",             "Scroll Page Down",                        "Pane",    "windowscroll pagedown",               true},
    {"client.scroll.top",                   "Scroll to Top",                           "Pane",    "windowscroll top",                    false},
    {"client.scroll.bottom",                "Scroll to Bottom",                        "Pane",    "windowscroll bottom",                 false},
    // keys and modes
    {"client.mode.enter",                   "Enter Mode",                              "Keys",    NULL,                                false},
    {"client.mode.exit",                    "Exit Mode",                               "Keys",    NULL,                                false},
    {"client.mode.exit_all",                "Exit All Modes",                          "Keys",    NULL,                                false},
    {"client.key_hints.show",               "Show Key Hints",                          "Keys",    "keys",                              false},
    // rextty
    {"client.palette.toggle",               "Command Palette…",                        "App",     "commands",                          false},
    {"client.config.reload",                "Reload Config",                           "App",     "reload",                            false},
    {"client.url.open",                     "Open URL or File",                        "App",     "open {url}",                        false},
    {"client.help",                         "Help",                                    "App",     "help",                              false},
    {"client.notice.dismiss",               "Dismiss Notice",                          "App",     "echo",                              false},
    // what rextty's own bindings run: a command line, the command line opened, a Lua function
    {"rextty.cmdline",                      "Command Line",                            "App",     NULL,                                false},
    {"rextty.cmd",                          "Run a Command",                           "App",     NULL,                                false},
    {"rextty.lua",                          "Run a Lua Function",                      "App",     NULL,                                false},
};
// clang-format on

// not offered in the lists: what needs a binding's arguments (a command line or a Lua function
// to run), and Rex's own (a key Rex's init.lua handles)
static bool action_hidden(const char *name)
{
    static const char *const hidden[] = {"rextty.cmd", "rextty.cmdline", "rextty.lua", "client.key.forward"};
    for (u64 i = 0; i < array_count(hidden); i++)
    {
        if (!strcmp(hidden[i], name))
        {
            return true;
        }
    }
    return false;
}

static const ClientAction *action_find(const char *name)
{
    for (u64 i = 0; i < array_count(actions); i++)
    {
        if (!strcmp(actions[i].name, name))
        {
            return &actions[i];
        }
    }
    return NULL;
}

static void action_declarations_json(Buffer *b)
{
    buffer_append_byte(b, '[');
    for (u64 i = 0; i < array_count(actions); i++)
    {
        if (i)
        {
            buffer_append_byte(b, ',');
        }
        buffer_append_text(b, "{\"name\":");
        json_quote_str(b, actions[i].name);
        buffer_append_text(b, ",\"kind\":\"client\",\"title\":");
        json_quote_str(b, actions[i].title);
        buffer_append_text(b, ",\"category\":");
        json_quote_str(b, actions[i].category);
        if (actions[i].repeats)
        {
            buffer_append_text(b, ",\"repeats\":true");
        }
        buffer_append_byte(b, '}');
    }
    buffer_append_byte(b, ']');
}

// a value from the arguments as command text ("" if missing)
static bool action_arg_text(const Json *args, const char *key, char *buf, u64 n)
{
    const Json *v = json_get(args, key);
    if (!v)
    {
        return false;
    }
    if (v->type == J_STR)
    {
        snprintf(buf, n, "%s", v->s);
    }
    else if (v->type == J_NUM)
    {
        snprintf(buf, n, "%g", v->n);
    }
    else if (v->type == J_BOOL)
    {
        snprintf(buf, n, "%s", v->b ? "true" : "false");
    }
    else
    {
        return false;
    }
    return true;
}

// the command, with {arg|default} filled in from the arguments
static s32 action_expand(const char *tmpl, const Json *args, Buffer *out)
{
    for (const char *p = tmpl; *p; p++)
    {
        if (*p != '{')
        {
            buffer_append_byte(out, *p);
            continue;
        }
        const char *end = strchr(p, '}');
        if (!end)
        {
            break;
        }
        char name[64], def[64] = "";
        snprintf(name, sizeof name, "%.*s", (s32)(end - p - 1), p + 1);
        char *bar = strchr(name, '|');
        bool has_def = bar != NULL;
        if (bar)
        {
            snprintf(def, sizeof def, "%s", bar + 1);
            *bar = 0;
        }
        char val[LINK_MAX_BYTES + 1]; // (room for the longest link `rex open` sends)
        const Json *given = json_get(args, name);
        if (given && given->type == J_STR && given->slen >= sizeof val)
        {
            fail("%s: longer than %d bytes", name, (s32)sizeof val - 1); // (not cut: a cut link opens another page)
            return -1;
        }
        if (!action_arg_text(args, name, val, sizeof val))
        {
            if (!has_def)
            {
                fail("needs %s", name);
                return -1;
            }
            snprintf(val, sizeof val, "%s", def);
        }
        bool quote = strchr(val, ' ') && !strchr(val, '"') && end[1]; // (the last word keeps its spaces anyway)
        if (quote)
        {
            buffer_append_byte(out, '"');
        }
        buffer_append_text(out, val);
        if (quote)
        {
            buffer_append_byte(out, '"');
        }
        p = end;
    }
    return 0;
}

// the command line a binding runs, into out (rextty.cmd's, or the command an action of rextty's runs with these
// arguments); false if it runs none
static bool action_command_line(const char *name, const char *args, Buffer *out)
{
    const ClientAction *a = action_find(name);
    if (!a || (!a->cmd && strcmp(name, "rextty.cmd")))
    {
        return false;
    }
    Json *j = args && *args ? json_parse(args, strlen(args)) : NULL;
    bool ok = true;
    if (a->cmd)
    {
        ok = action_expand(a->cmd, j, out) == 0;
        clear_error(); // (a binding without the arguments it needs: it runs nothing)
    }
    else
    {
        const char *line = json_get_str(j, "command", "");
        line += strspn(line, ": ");
        buffer_append_text(out, line);
    }
    json_free(j);
    return ok && out->len;
}

// ---------------------------------------------------------------------------
// running

static s32 action_execute(const char *name, const Json *args, const char *origin);

// A link opens on this machine's desktop: a server on another machine opens none, by a key it binds or by its answer
// to one.
static bool action_server_may_open(const char *name)
{
    return strcmp(name, "client.url.open") != 0 || address_is_local(&app.rex.address);
}

static void action_run_client_actions(const Json *list)
{
    for (const Json *a = list ? list->child : NULL; a; a = a->next)
    {
        clear_error();
        const char *name = json_get_str(a, "action", "");
        if (action_hidden(name) || !action_server_may_open(name))
        { // (command lines and Lua: only the user's keys run them)
            LOG("the server asked for %s: refused", name);
            continue;
        }
        if (action_execute(name, json_get(a, "args"), "api"))
        {
            notify_failure(NULL);
        }
    }
}

static void action_on_server_action(void *context, const Json *payload, const Json *error)
{
    char *name = context;
    if (error)
    {
        notify(true, "%s: %s", name, json_get_str(error, "message", "failed"));
    }
    else
    {
        action_run_client_actions(json_get(payload, "client_actions"));
    }
}

static void action_server_action(const char *name, const char *args_json, const char *origin)
{
    Buffer b = {0};
    buffer_append_text(&b, "{\"action\":");
    json_quote_str(&b, name);
    if (args_json && *args_json)
    {
        buffer_printf(&b, ",\"args\":%s", args_json);
    }
    buffer_append_text(&b, ",\"session_id\":");
    json_quote_str(&b, app.session_id);
    if (app.focused[0] && !strncmp(name, "com.", 4))
    { // (a block's action: the focused block)
        buffer_append_text(&b, ",\"block_id\":");
        json_quote_str(&b, app.focused_buffer);
    }
    buffer_printf(&b, ",\"origin\":\"%s\"}", !strcmp(origin, "key") || !strcmp(origin, "palette") ? origin : "api");
    rex_call_with(&app.rex, "client.action", (char *)b.p, action_on_server_action, NULL, name, strlen(name) + 1);
    buffer_free(&b);
}

static s32 action_execute(const char *name, const Json *args, const char *origin)
{
    const ClientAction *a = action_find(name);
    if (!a || !a->cmd)
    { // (one that runs a command resets it there, unless it is historyback or historyforward)
        if (strcmp(name, "rextty.cmd"))
        {
            navigation_history_reset();
        }
    }
    if (!a)
    {
        if (!strcmp(name, "client.key.forward"))
        {
            return 0; // (only a key can)
        }
        if (!strncmp(name, "rextty.", 7))
        { // (rextty's own names: Rex would only say it has no such action)
            fail("no action %s", name);
            return -1;
        }
        ArenaTemp scratch = scratch_begin(NULL);
        Buffer text = {.arena = scratch.arena};
        if (args)
        {
            json_write(&text, args);
        }
        action_server_action(name, args ? (char *)text.p : NULL, origin);
        scratch_end(scratch);
        return 0;
    }
    if (!a->cmd)
    { // special
        if (!strcmp(name, "rextty.cmdline"))
        {
            command_line(NULL);
            return 0;
        }
        if (!strcmp(name, "rextty.cmd"))
        {
            return command_run(json_get_str(args, "command", ""));
        }
        if (!strcmp(name, "rextty.lua"))
        {
            return config_call_ref((s32)json_get_int(args, "ref", 0, 0, INT32_MAX), NULL);
        }
        if (!strcmp(name, "client.mode.enter"))
        {
            const char *mode = json_get_str(args, "name", NULL);
            if (!mode)
            {
                fail("client.mode.enter needs a name");
                return -1;
            }
            keymap_mode_enter(mode, json_get_bool(args, "once", false));
            return 0;
        }
        if (!strcmp(name, "client.mode.exit"))
        {
            keymap_mode_exit();
        }
        if (!strcmp(name, "client.mode.exit_all"))
        {
            keymap_mode_exit_all();
        }
        return 0;
    }
    Buffer line = {0};
    s32 r = action_expand(a->cmd, args, &line);
    if (!r)
    {
        r = command_run((char *)line.p);
    }
    buffer_free(&line);
    if (r && !error_names(name))
    { // name the action the user ran, in place of the command it runs
        char command[64], text[512];
        copy_text(command, sizeof command, a->cmd);
        command[strcspn(command, " ")] = 0;
        take_error(text, sizeof text);
        u64 skip = error_names_in(text, command) ? strlen(command) + 2 : 0;
        fail("%s: %s", name, text + skip);
    }
    return r;
}

static void action_run(const char *name, const char *args_json, const char *origin)
{
    Json *args = args_json && *args_json ? json_parse(args_json, strlen(args_json)) : NULL;
    clear_error();
    if (action_execute(name, args, origin))
    {
        notify_failure(NULL);
    }
    json_free(args);
}

// "pane.split direction=down", "pane.split down", "pane.split {\"direction\":\"down\"}"
static s32 action_line(const char *line)
{
    while (*line == ' ')
    {
        line++;
    }
    char name[160];
    u64 n = strcspn(line, " ");
    snprintf(name, sizeof name, "%.*s", (s32)MIN(n, sizeof name - 1), line);
    const char *rest = line + n;
    while (*rest == ' ')
    {
        rest++;
    }
    Buffer args = {0};
    if (*rest == '{')
    {
        buffer_append_text(&args, rest);
    }
    else if (*rest)
    {
        buffer_append_byte(&args, '{');
        ArenaTemp scratch = scratch_begin(NULL);
        char *copy = arena_copy_text(scratch.arena, rest);
        s32 k = 0;
        for (char *save = NULL, *w = strtok_r(copy, " ", &save); w; w = strtok_r(NULL, " ", &save), k++)
        {
            char *eq = strchr(w, '=');
            const char *key = w, *val = w;
            char first[64] = "";
            if (eq)
            {
                *eq = 0;
                val = eq + 1;
            }
            else
            { // a bare value: the action's first argument
                const ClientAction *a = action_find(name);
                const char *br = a && a->cmd ? strchr(a->cmd, '{') : NULL;
                if (!br || k)
                {
                    scratch_end(scratch);
                    buffer_free(&args);
                    fail("%s: write arguments as name=value", name);
                    return -1;
                }
                snprintf(first, sizeof first, "%.*s", (s32)strcspn(br + 1, "|}"), br + 1);
                key = first;
            }
            if (k)
            {
                buffer_append_byte(&args, ',');
            }
            json_quote_str(&args, key);
            buffer_append_byte(&args, ':');
            if (json_is_number(val))
            {
                buffer_append_text(&args, val);
            }
            else if (!strcmp(val, "true") || !strcmp(val, "false"))
            {
                buffer_append_text(&args, val);
            }
            else
            {
                json_quote_str(&args, val);
            }
        }
        scratch_end(scratch);
        buffer_append_byte(&args, '}');
    }
    Json *j = args.len ? json_parse((char *)args.p, args.len) : NULL;
    s32 r = 0;
    if (args.len && !j)
    {
        fail("%s: bad arguments", name);
        r = -1;
    }
    else
    {
        r = action_execute(name, j, "palette");
    }
    json_free(j);
    buffer_free(&args);
    return r;
}

// another client asked: perform it and answer
// `rex open` (client.url.open) is taken only from the rex CLI on the server's Unix
// socket as this user, at most 5 times in 30 s (as rex-ox and rex-rune): a link opens on the user's desktop, so nothing
// else may ask for it
static bool action_url_open_is_allowed(const char *name, const Json *payload)
{
    const Json *requester = json_get(payload, "requester");
    const Json *info = json_get(requester, "info"), *principal = json_get(requester, "principal");
    if (strcmp(json_get_str(payload, "origin", ""), "cli") != 0 || strcmp(json_get_str(info, "kind", ""), "cli") != 0 ||
        strcmp(json_get_str(info, "name", ""), "rex") != 0 ||
        strcmp(json_get_str(principal, "kind", ""), "peer") != 0 ||
        strcmp(json_get_str(principal, "transport", ""), "unix") != 0 ||
        json_get_num(principal, "uid", -1) != (f64)getuid())
    {
        fail("%s: only the rex command on this machine may open links in rextty", name);
        return false;
    }
    if (!address_is_local(&app.rex.address))
    { // (the server on another machine wrote all of the above)
        fail("%s: only a server on this machine may open links in rextty", name);
        return false;
    }
    static f64 opened_at[5]; // (the last five, oldest first)
    f64 now = time_now_ms();
    if (opened_at[0] && now - opened_at[0] < 30000)
    {
        fail("%s: too many links at once (5 in 30 s)", name);
        return false;
    }
    memmove(opened_at, opened_at + 1, sizeof opened_at - sizeof opened_at[0]);
    opened_at[array_count(opened_at) - 1] = now;
    return true;
}

// What another client may ask for with remote_control "view" (rex-rune's rule): moving around and looking, opening
// a link (`rex open`, checked again) and muting a tab; not making, closing or typing anything.
static bool action_changes_only_the_view(const char *name)
{
    static const char *const names[] = {
        "session.select",      "client.tab.goto",  "client.tab.next", "client.tab.previous", "pane.focus",
        "pane.focus.left",     "pane.focus.right", "pane.focus.up",   "pane.focus.down",     "pane.focus_next",
        "pane.focus_previous", "pane.zoom",        "client.url.open", "client.tab.mute",     "client.tab.unread"};
    for (u64 i = 0; i < array_count(names); i++)
    {
        if (!strcmp(name, names[i]))
        {
            return true;
        }
    }
    return false;
}

// the answer to a call: its result (JSON), or an error (error_code not NULL)
static void action_reply(const char *call_id, const char *result_json, const char *error_code, const char *message)
{
    Buffer b = {0};
    buffer_append_text(&b, "{\"call_id\":");
    json_quote_str(&b, call_id);
    if (error_code)
    {
        buffer_printf(&b, ",\"error\":{\"code\":\"%s\",\"message\":", error_code);
        json_quote_str(&b, message);
        buffer_append_text(&b, "}}");
    }
    else
    {
        buffer_printf(&b, ",\"result\":%s}", result_json);
    }
    rex_call(&app.rex, "client.reply", (char *)b.p, NULL, NULL);
    buffer_free(&b);
}

static void action_on_perform(const Json *payload)
{
    const char *call_id = json_get_str(payload, "call_id", "");
    const char *name = json_get_str(payload, "action", "");
    char err[256];
    s32 r;
    clear_error();
    if (!action_find(name))
    {
        fail("rextty has no action %s", name);
        r = -1;
    }
    else if (action_hidden(name))
    { // (a command line or a Lua function to run: rextty's own, never another client's, whatever remote_control says)
        fail("%s is rextty's own: other clients can't run it", name);
        r = -1;
    }
    else if (app.opt.remote_control == REMOTE_OFF)
    {
        fail(
            "rextty takes no actions from other clients (rextty.opt.remote_control = \"view\" or \"all\" allows them)");
        r = -1;
    }
    else if (app.opt.remote_control == REMOTE_VIEW && !action_changes_only_the_view(name))
    {
        fail("rextty takes only actions that change the view from other clients (rextty.opt.remote_control = \"all\" "
             "allows %s)",
             name);
        r = -1;
    }
    else if (!strcmp(name, "client.url.open") && !action_url_open_is_allowed(name, payload))
    {
        r = -1;
    }
    else
    {
        r = action_execute(name, json_get(payload, "args"), json_get_str(payload, "origin", "api"));
    }
    if (r && !take_error(err, sizeof err))
    {
        copy_text(err, sizeof err, "failed");
    }
    action_reply(call_id, "null", r ? action_find(name) ? "failed" : "not_found" : NULL, err);
}

// The next action a user can name, rextty's and then the server's own (i: 0 to start; false: no more).
static bool action_next(s32 *i, const char **name, const char **title)
{
    s32 own_count = (s32)array_count(actions);
    while (*i < own_count + keymap_state.server_action_count)
    {
        s32 at = (*i)++;
        const ServerAction *server = at < own_count ? NULL : &keymap_state.server_actions[at - own_count];
        *name = server ? server->name : actions[at].name;
        *title = server ? server->title : actions[at].title;
        if (!action_hidden(*name) && !(server && action_find(*name)))
        {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// names for people

static bool action_title(const char *name, const char *args, char *buf, u64 n)
{
    if (!strcmp(name, "rextty.cmd"))
    { // (rextty's own bindings: the command line they run)
        Json *j = args && *args ? json_parse(args, strlen(args)) : NULL;
        snprintf(buf, n, ":%s", json_get_str(j, "command", ""));
        json_free(j);
        return true;
    }
    static const struct
    {
        const char *name, *title;
    } plumbing[] = {
        {"rextty.cmdline", ":"},
        {"rextty.lua", "(a Lua function)"},
        {"client.key.forward", "(a function in Rex's init.lua)"},
    };
    for (u64 i = 0; i < array_count(plumbing); i++)
    {
        if (!strcmp(name, plumbing[i].name))
        {
            snprintf(buf, n, "%s", plumbing[i].title);
            return true;
        }
    }
    const char *title = NULL;
    const ClientAction *a = action_find(name);
    if (a)
    {
        title = a->title;
    }
    for (s32 i = 0; !title && i < keymap_state.server_action_count; i++)
    {
        title = strcmp(keymap_state.server_actions[i].name, name) ? NULL : keymap_state.server_actions[i].title;
    }
    if (!title)
    {
        snprintf(buf, n, "%s", name);
        return false;
    }
    char detail[128] = "";
    if (args && *args)
    { // the argument people care about
        Json *j = json_parse(args, strlen(args));
        static const char *const keys[] = {"direction", "index", "count", "key", "name", "command", "text"};
        for (u64 i = 0; j && i < array_count(keys) && !detail[0]; i++)
        {
            char v[100];
            if (action_arg_text(j, keys[i], v, sizeof v))
            {
                snprintf(detail, sizeof detail, " (%s)", v);
            }
        }
        json_free(j);
    }
    snprintf(buf, n, "%s%s", title, detail);
    return true;
}

// ---------------------------------------------------------------------------
// questions from actions in Rex's init.lua (rex.ui.input, rex.ui.pick)

static struct
{
    char call_id[96];
    Arena *arena; // a pick's items, while it is open
    char **ids, **lines;
    bool *marked; // (multiple: the items chosen so far)
    s32 count;
    bool multiple;    // several items may be chosen (tab marks them)
    bool allow_other; // the text typed may be the answer (one item only)
    char label[200];
} action_ask;

static void action_ask_free_items(void)
{
    arena_release(action_ask.arena);
    action_ask.arena = NULL;
    action_ask.ids = action_ask.lines = NULL;
    action_ask.marked = NULL;
    action_ask.count = 0;
}

static void action_ask_reply(const char *result_json, const char *error_code, const char *message)
{
    if (action_ask.call_id[0]) // (else it ended meanwhile)
    {
        action_reply(action_ask.call_id, result_json, error_code, message);
        action_ask.call_id[0] = 0;
    }
}

static void action_on_ask_input(void *context, s32 index, const char *text, const char *key)
{
    if (!text)
    {
        action_ask_reply("{\"cancelled\":true}", NULL, NULL);
        return;
    }
    Buffer r = {0};
    buffer_append_text(&r, "{\"text\":");
    json_quote_str(&r, text);
    buffer_append_byte(&r, '}');
    action_ask_reply((char *)r.p, NULL, NULL);
    buffer_free(&r);
}

static void action_on_ask_pick(void *context, s32 idx, const char *query, const char *key);

// the pick's list in the minibuffer (again after tab marks an item: chosen is the item to stand on, query what was
// typed); 0, or -1
static s32 action_ask_open_pick(s32 chosen, const char *query)
{
    ArenaTemp scratch = scratch_begin(action_ask.arena);
    const char **lines = arena_push_array(scratch.arena, const char *, MAX(action_ask.count, 1));
    for (s32 i = 0; i < action_ask.count; i++)
    {
        lines[i] = action_ask.lines[i];
        if (action_ask.multiple)
        {
            char line[620];
            snprintf(line, sizeof line, "%s %s", action_ask.marked[i] ? "●" : " ", action_ask.lines[i]);
            lines[i] = arena_copy_text(scratch.arena, line);
        }
    }
    PickerOptions picker_options = {.prompt = action_ask.label,
                                    .hint = action_ask.multiple ? "tab marks · enter: the marked ones (none: this one)"
                                            : action_ask.allow_other ? "enter with no match: the text typed"
                                                                     : NULL,
                                    .keys = action_ask.multiple ? "tab" : NULL,
                                    .keep_order = true, // (in the script's order)
                                    .initial = query,
                                    .selected = chosen};
    s32 result = picker_open(lines, action_ask.count, &picker_options, action_on_ask_pick, NULL, 0);
    scratch_end(scratch);
    return result;
}

static void action_on_ask_pick(void *context, s32 idx, const char *query, const char *key)
{
    bool chosen = idx >= 0 && idx < action_ask.count;
    if (query && key && !strcmp(key, "tab") && action_ask.multiple)
    { // (mark it, or not, and on to the next)
        if (chosen)
        {
            action_ask.marked[idx] = !action_ask.marked[idx];
        }
        if (action_ask_open_pick(chosen ? MIN(idx + 1, action_ask.count - 1) : 0, query) == 0)
        {
            return;
        }
        query = NULL; // (couldn't show it again: cancelled)
    }
    Buffer r = {0};
    if (!query)
    {
        buffer_append_text(&r, "{\"cancelled\":true}");
    }
    else if (action_ask.multiple)
    {
        buffer_append_text(&r, "{\"ids\":[");
        bool any = false;
        for (s32 i = 0; i < action_ask.count; i++)
        {
            if (action_ask.marked[i])
            {
                buffer_append_text(&r, any ? "," : ""), json_quote_str(&r, action_ask.ids[i]), any = true;
            }
        }
        if (!any && chosen)
        {
            json_quote_str(&r, action_ask.ids[idx]);
        }
        buffer_append_text(&r, "]}");
    }
    else if (chosen)
    {
        buffer_append_text(&r, "{\"ids\":[");
        json_quote_str(&r, action_ask.ids[idx]);
        buffer_append_text(&r, "]}");
    }
    else if (action_ask.allow_other && *query)
    {
        buffer_append_text(&r, "{\"text\":");
        json_quote_str(&r, query);
        buffer_append_byte(&r, '}');
    }
    else
    {
        buffer_append_text(&r, "{\"cancelled\":true}");
    }
    action_ask_reply((char *)r.p, NULL, NULL);
    buffer_free(&r);
    action_ask_free_items();
}

static void action_on_prompt(const Json *pl)
{
    const char *call_id = json_get_str(pl, "call_id", "");
    const Json *pr = json_get(pl, "prompt");
    const char *kind = json_get_str(pr, "kind", "");
    if (action_ask.call_id[0] || app_modal())
    { // (one question at a time)
        action_reply(call_id, NULL, "refused", "rextty is already asking something");
        return;
    }
    snprintf(action_ask.call_id, sizeof action_ask.call_id, "%s", call_id);
    char label[200];
    const char *title = json_get_str(pr, "title", json_get_str(pl, "action", "?"));
    if (!strcmp(kind, "input"))
    {
        snprintf(label, sizeof label, "%s: ", title);
        prompt_open(label, json_get_str(pr, "value", NULL), false, action_on_ask_input, NULL, 0);
        return;
    }
    if (!strcmp(kind, "pick"))
    {
        action_ask_free_items();
        const Json *items = json_get(pr, "items");
        action_ask.arena = arena_create(16 * 1024);
        action_ask.ids = arena_push_array(action_ask.arena, char *, json_len(items));
        action_ask.lines = arena_push_array(action_ask.arena, char *, json_len(items));
        action_ask.marked = arena_push_array(action_ask.arena, bool, MAX(json_len(items), 1));
        action_ask.multiple = json_get_bool(pr, "multiple", false);
        action_ask.allow_other =
            !action_ask.multiple && json_get_bool(pr, "allow_other", false); // (as Rex's: not both)
        for (const Json *it = items ? items->child : NULL; it; it = it->next)
        {
            const char *id = it->type == J_STR ? it->s : json_get_str(it, "id", "");
            const char *t = it->type == J_STR ? it->s : json_get_str(it, "title", id);
            const char *sub = it->type == J_STR ? "" : json_get_str(it, "subtitle", "");
            const char *detail = it->type == J_STR ? "" : json_get_str(it, "detail", "");
            char line[600];
            snprintf(line, sizeof line, "%-*s %s%s%s", 30 + (s32)strlen(t) - screen_text_columns(t), t, sub,
                     *detail ? "  " : "", detail);
            action_ask.marked[action_ask.count] = action_ask.multiple && it->type != J_STR &&
                                                  json_get_bool(it, "selected", false); // (chosen at the start)
            action_ask.ids[action_ask.count] = arena_copy_text(action_ask.arena, id);
            action_ask.lines[action_ask.count++] = arena_copy_text(action_ask.arena, line);
        }
        snprintf(action_ask.label, sizeof action_ask.label, "%s ", title);
        if ((!action_ask.count && !action_ask.allow_other) || action_ask_open_pick(0, NULL))
        {
            action_ask_free_items();
            action_ask_reply(NULL, "internal", "rextty couldn't show the list");
        }
        return;
    }
    action_ask_reply(NULL, "not_supported", "rextty can't show this kind of question");
}

static void action_on_prompt_ended(const Json *pl)
{
    if (!action_ask.call_id[0] || strcmp(json_get_str(pl, "call_id", ""), action_ask.call_id) != 0)
    {
        return;
    }
    action_ask.call_id[0] = 0; // (answered elsewhere: close ours without replying)
    if (app.pick.on)
    {
        picker_close();
    }
}

static void action_free_all(void)
{
    action_ask_free_items();
}
