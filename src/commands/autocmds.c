// The events and the functions that run on them (rextty.autocmd), as Neovim's autocommands: which there are, whose
// pattern, buffer and group an event fits, and running them, now or from app_tick.

typedef enum
{
    ABOUT_SESSION,
    ABOUT_TAB,
    ABOUT_BUFFER,
    ABOUT_BUFFERTYPE,
    ABOUT_THEME,
    ABOUT_MODE,
    ABOUT_CLIENT,
    ABOUT_AGENT,
    ABOUT_ITSELF, // the user's own events: the pattern is the event's name
} AutocmdAbout;

static const struct
{
    const char *name;
    AutocmdAbout about; // what its patterns are compared with
} autocmd_events[] = {
    {"attached", ABOUT_SESSION},
    {"session_changed", ABOUT_SESSION},
    {"session_closing", ABOUT_SESSION},
    {"leaving", ABOUT_SESSION},
    {"tab_changed", ABOUT_TAB},
    {"tab_closing", ABOUT_TAB},
    {"window_changed", ABOUT_BUFFER},
    {"window_closing", ABOUT_BUFFER},
    {"buffertype", ABOUT_BUFFERTYPE},
    {"buffer_opened", ABOUT_BUFFER},
    {"buffer_closing", ABOUT_BUFFER},
    {"buffer_closed", ABOUT_BUFFER},
    {"buffer_hidden", ABOUT_BUFFER},
    {"buffer_shown", ABOUT_BUFFER},
    {"command_finished", ABOUT_BUFFER},
    {"buffer_exited", ABOUT_BUFFER},
    {"bell", ABOUT_BUFFER},
    {"agent_changed", ABOUT_AGENT},
    {"theme_changed", ABOUT_THEME},
    {"mode_changed", ABOUT_MODE},
    {"client_attached", ABOUT_CLIENT},
    {"client_detached", ABOUT_CLIENT},
    {"user", ABOUT_ITSELF},
};

// a function for one event (rextty.autocmd.set with a list of them makes one for each, of the same id)
typedef struct
{
    s32 id; // 0: removed while an event ran, for autocmd_tidy
    s32 event;
    s32 ref;            // in the Lua registry: { fn, desc, pattern = { "..." } }
    char buffer_id[96]; // only this buffer's ("": any)
    char group[64];
    bool once;
} Autocmd;

static struct
{
    Autocmd *items; // (in config_arena: they belong to the Lua state, and go with it)
    s32 count, capacity;
    s32 last_id; // (ids are never given twice in one Lua state)
    s32 depth;   // events running, one from another's autocmd
} autocmds;

#define AUTOCMD_MAX_DEPTH 10 // events from the autocmds of events: Neovim's limit (its E218)

static s32 autocmd_event_index(const char *name)
{
    for (s32 i = 0; i < (s32)array_count(autocmd_events); i++)
    {
        if (!strcmp(autocmd_events[i].name, name))
        {
            return i;
        }
    }
    return -1;
}

static bool autocmd_event_has_buffer(s32 event)
{
    AutocmdAbout about = autocmd_events[event].about;
    return about == ABOUT_BUFFER || about == ABOUT_BUFFERTYPE || about == ABOUT_AGENT || about == ABOUT_ITSELF;
}

// ---------------------------------------------------------------------------
// the list of them

static void autocmd_add(s32 id, s32 event, s32 ref, const char *group, const char *buffer_id, bool once)
{
    Autocmd *autocmd = arena_array_push(config_arena, autocmds.items, autocmds.count, autocmds.capacity);
    *autocmd = (Autocmd){.id = id, .event = event, .ref = ref, .once = once};
    copy_text(autocmd->buffer_id, sizeof autocmd->buffer_id, buffer_id);
    copy_text(autocmd->group, sizeof autocmd->group, group);
}

static s32 autocmd_new_id(void)
{
    return ++autocmds.last_id;
}

static void autocmd_remove(s32 i)
{
    config_unref(autocmds.items[i].ref);
    autocmds.items[i].id = autocmds.items[i].ref = 0;
}

static void autocmd_tidy(void)
{
    if (autocmds.depth)
    {
        return; // (an event goes through them: when it's done)
    }
    s32 kept = 0;
    for (s32 i = 0; i < autocmds.count; i++)
    {
        if (autocmds.items[i].id)
        {
            autocmds.items[kept++] = autocmds.items[i];
        }
    }
    autocmds.count = kept;
}

static void autocmd_forget_all(void)
{
    memset(&autocmds, 0, sizeof autocmds);
}

static bool autocmd_is_awaited(s32 event)
{
    for (s32 i = 0; i < autocmds.count; i++)
    {
        if (autocmds.items[i].id && autocmds.items[i].event == event)
        {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// running them

// the name of what the event is about, for the patterns: while it can be looked up (a closed buffer's can't later)
static void autocmd_name(s32 event, AutocmdArgs *args)
{
    if (!autocmd_is_awaited(event))
    {
        return;
    }
    if (autocmd_events[event].about == ABOUT_SESSION && !args->name[0] && !strcmp(args->session, app.session_id))
    {
        copy_text(args->name, sizeof args->name, app.session_label);
    }
    else if (autocmd_events[event].about == ABOUT_TAB && !args->name[0])
    {
        for (s32 i = 0; i < app.tab_count; i++)
        {
            if (!strcmp(app.tabs[i].id, args->tab))
            {
                char name[160];
                copy_text(args->name, sizeof args->name, tab_name(&app.tabs[i], name, sizeof name));
            }
        }
    }
    else if (autocmd_events[event].about == ABOUT_BUFFER)
    {
        const char *name = view_block_label(args->pane), *program = title_get(args->pane);
        const Activity *activity = activity_get(args->pane);
        if (!args->name[0])
        {
            copy_text(args->name, sizeof args->name, name ? name : "");
        }
        if (!args->program[0])
        {
            copy_text(args->program, sizeof args->program, program ? program : activity ? activity->program : "");
        }
    }
}

// The text that fits one of the autocmd's patterns: the name of what the event is about, or a buffer's program (an
// agent's status, or its name). Without a pattern, the first there is; NULL: none fits. The autocmd's table is on top
// of the stack.
static const char *autocmd_match(s32 event, const AutocmdArgs *args)
{
    const char *texts[2] = {args->name, args->program};
    switch (autocmd_events[event].about)
    {
        case ABOUT_BUFFERTYPE:
            texts[1] = args->buffertype;
            break;
        case ABOUT_THEME:
            texts[1] = args->theme;
            break;
        case ABOUT_MODE:
            texts[1] = args->mode;
            break;
        case ABOUT_AGENT:
            texts[0] = args->name[0] ? args->name : args->status, texts[1] = args->agent;
            break;
        case ABOUT_SESSION:
        case ABOUT_TAB:
        case ABOUT_BUFFER:
        case ABOUT_CLIENT:
        case ABOUT_ITSELF:
            break;
    }
    const char *found = NULL;
    lua_getfield(config_lua, -1, "pattern");
    if (!lua_istable(config_lua, -1))
    {
        found = texts[0][0] ? texts[0] : texts[1];
    }
    for (s32 i = 1; !found; i++)
    {
        lua_rawgeti(config_lua, -1, i);
        const char *pattern = lua_tostring(config_lua, -1);
        for (s32 k = 0; k < 2 && pattern && !found; k++)
        {
            // (an empty text only when both are: "*" fits a buffer without a name, once)
            bool is_there = texts[k][0] || (!k && !texts[1][0]);
            found = is_there && !fnmatch(pattern, texts[k], 0) ? texts[k] : NULL;
        }
        lua_pop(config_lua, 1);
        if (!pattern)
        {
            break;
        }
    }
    lua_pop(config_lua, 1);
    return found;
}

// the table an autocmd gets: { id, event, match, group, session, and what the event is about }
static void autocmd_push_args(const Autocmd *autocmd, const AutocmdArgs *args, const char *match)
{
    lua_createtable(config_lua, 0, 10);
    const struct
    {
        const char *name, *value;
    } fields[] = {{"event", autocmd_events[autocmd->event].name},
                  {"group", autocmd->group},
                  {"session", args->session},
                  {"tab", args->tab},
                  {"buffer", args->pane},
                  {"buffertype", args->buffertype},
                  {"theme", args->theme},
                  {"mode", args->mode},
                  {"client", args->client},
                  {"agent", args->agent}};
    for (u64 i = 0; i < array_count(fields); i++)
    {
        if (fields[i].value[0])
        {
            lua_pushstring(config_lua, fields[i].value), lua_setfield(config_lua, -2, fields[i].name);
        }
    }
    lua_pushinteger(config_lua, autocmd->id), lua_setfield(config_lua, -2, "id");
    lua_pushstring(config_lua, match), lua_setfield(config_lua, -2, "match");
    if (autocmd_events[autocmd->event].about == ABOUT_AGENT)
    { // ("" says something: idle)
        lua_pushstring(config_lua, args->status), lua_setfield(config_lua, -2, "status");
    }
    if (args->has_exit_code)
    {
        lua_pushinteger(config_lua, args->exit_code), lua_setfield(config_lua, -2, "exit_code");
    }
    if (args->data_ref)
    {
        lua_rawgeti(config_lua, LUA_REGISTRYINDEX, args->data_ref), lua_setfield(config_lua, -2, "data");
    }
}

// Each autocmd the event fits. stops: the first that fails ends it, and its error is the caller's to tell (-1); else
// errors are told here, and the next one runs.
static s32 autocmd_run(const char *event_name, const AutocmdArgs *given, const char *group, bool stops)
{
    tutor_note(event_name); // (an exercise may wait for it)
    s32 event = autocmd_event_index(event_name), failed = 0;
    if (!config_lua || event < 0 || !autocmd_is_awaited(event))
    {
        return 0;
    }
    if (autocmds.depth == AUTOCMD_MAX_DEPTH)
    {
        clear_error();
        fail("autocmd: %s: autocmds that cause each other's events without end", event_name);
        if (!stops)
        {
            notify_failure(NULL);
        }
        return stops ? -1 : 0;
    }
    AutocmdArgs args = given ? *given : (AutocmdArgs){0};
    if (!args.session[0])
    {
        copy_text(args.session, sizeof args.session, app.session_id);
    }
    autocmd_name(event, &args);
    s32 count = autocmds.count; // (one an autocmd adds waits for the next event: no endless emit)
    autocmds.depth++;
    for (s32 i = 0; i < count && !failed; i++)
    {
        const Autocmd autocmd = autocmds.items[i]; // (a copy: what runs can add some, and the array moves)
        if (!autocmd.id || autocmd.event != event || (group && strcmp(group, autocmd.group) != 0) ||
            (autocmd.buffer_id[0] && strcmp(autocmd.buffer_id, args.pane) != 0))
        {
            continue;
        }
        lua_rawgeti(config_lua, LUA_REGISTRYINDEX, autocmd.ref);
        const char *match = autocmd_match(event, &args);
        if (match)
        {
            lua_getfield(config_lua, -1, "fn");
            autocmd_push_args(&autocmd, &args, match);
            if (autocmd.once)
            {
                autocmd_remove(i); // (before it runs: it may cause its own event)
            }
            clear_error(); // (a call from Lua's side starts clean)
            s32 result = stops ? config_try(1, 1) : config_pcall(1, 1);
            if (!result)
            { // (true: it is done, as a Neovim callback says it)
                if (lua_isboolean(config_lua, -1) && lua_toboolean(config_lua, -1) && autocmds.items[i].id)
                {
                    autocmd_remove(i);
                }
                lua_pop(config_lua, 1);
            }
            failed = stops ? result : 0;
            if (!failed)
            {
                clear_error(); // (notified)
            }
        }
        lua_pop(config_lua, 1);
    }
    autocmds.depth--;
    autocmd_tidy();
    return failed;
}

static void autocmd_emit_group(const char *event, const AutocmdArgs *args, const char *group)
{
    autocmd_run(event, args, group, false);
}

static void autocmd_emit_with(const char *event, const AutocmdArgs *args)
{
    autocmd_run(event, args, NULL, false);
    for (s32 i = 0; !strcmp(event, "buffer_closed") && args->pane[0] && i < autocmds.count; i++)
    { // (its own go with it)
        if (autocmds.items[i].id && !strcmp(autocmds.items[i].buffer_id, args->pane))
        {
            autocmd_remove(i);
        }
    }
    autocmd_tidy();
}

static void autocmd_emit(const char *event)
{
    autocmd_emit_with(event, NULL);
}

static s32 autocmd_emit_closing(const char *event, const AutocmdArgs *args, bool force)
{
    return autocmd_run(event, args, NULL, !force);
}

// Events waiting for app_tick. What a program can print without end mustn't crowd out the rest: a pane's bells are one
// a tick, its other events of a kind at most AUTOCMD_FLOOD. Past 256 the first are kept: an autocmd isn't a log.
enum
{
    AUTOCMD_FLOOD = 16
};
static struct
{
    char event[32];
    AutocmdArgs args;
} autocmd_queue[256];
static s32 autocmd_queue_count;
static s32 autocmd_queue_at; // the next to run
static bool autocmd_queue_running;

static void autocmd_emit_later(const char *event, const AutocmdArgs *args)
{
    AutocmdArgs queued = args ? *args : (AutocmdArgs){0};
    if (!queued.session[0])
    { // (the session it happened in, not the one shown when it runs)
        copy_text(queued.session, sizeof queued.session, app.session_id);
    }
    s32 same_count = 0, last_same = -1, max_same = !strcmp(event, "bell") ? 1 : AUTOCMD_FLOOD;
    for (s32 i = 0; queued.pane[0] && i < autocmd_queue_count; i++)
    {
        if (!strcmp(autocmd_queue[i].event, event) && !strcmp(autocmd_queue[i].args.pane, queued.pane))
        {
            same_count++, last_same = i;
        }
    }
    // (too many: the newest takes the last one's place, as it says how things are now)
    bool replace = same_count >= max_same;
    s32 at = replace ? last_same : autocmd_queue_count;
    if (at < autocmd_queue_at || at == (s32)array_count(autocmd_queue))
    {
        return;
    }
    if (config_lua)
    {
        autocmd_name(autocmd_event_index(event), &queued);
    }
    copy_text(autocmd_queue[at].event, sizeof autocmd_queue[0].event, event);
    autocmd_queue[at].args = queued;
    autocmd_queue_count += !replace;
}

static void autocmd_emit_queued(void)
{
    if (autocmd_queue_running)
    {
        return; // (an autocmd that ticks again: the outer loop runs what was queued)
    }
    autocmd_queue_running = true;
    for (s32 i = 0; i < autocmd_queue_count; i++)
    {                                             // (an autocmd that queues another: it runs in this loop too)
        AutocmdArgs args = autocmd_queue[i].args; // (copies: what an autocmd queues can't change them)
        char event[32];
        copy_text(event, sizeof event, autocmd_queue[i].event);
        autocmd_queue_at = i + 1;
        autocmd_emit_with(event, &args);
    }
    autocmd_queue_count = autocmd_queue_at = 0;
    autocmd_queue_running = false;
}
