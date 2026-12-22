// Configuration in Lua (LuaJIT): ~/.config/rextty/init.lua and the `rextty`
// module, shaped after Neovim's API (keymap.set, opt, ui.select, ...).

static lua_State *config_lua;
static Arena *config_arena; // as long as the Lua state: what the config made (its commands)
static char config_dir[1024];

static lua_State *config_state(void)
{
    return config_lua;
}

#define AUTOCMDS "rextty.autocmds" // registry: id -> {event = name, fn = function, desc = text}
#define THEMES "rextty.themes"     // registry: name -> a table of colours (rextty.theme.set)

// the events rextty.autocmd.set takes
static const char *const autocmd_events[] = {
    "attached",       "session_changed",  "tab_changed",   "window_changed", "buffertype",
    "theme_changed",  "mode_changed",     "buffer_opened", "buffer_closed",  "buffer_hidden",
    "buffer_shown",   "command_finished", "buffer_exited", "bell",           "client_attached",
    "client_detached"};
static s32 config_autocmd_last_id; // (ids are never given twice in one Lua state)

// ---------------------------------------------------------------------------
// calling into Lua

static s32 config_traceback(lua_State *l)
{
    const char *msg = lua_tostring(l, 1);
    luaL_traceback(l, l, msg ? msg : "(error)", 1);
    return 1;
}

static u64 config_generation; // the Lua state's: one more for each (a ref kept from an older one means nothing)
static s32 config_running;    // Lua calls running (the state mustn't be closed under them)
static bool config_in_setup;  // init.lua is running (the keymap is fetched once it's done)

static s32 config_busy(void)
{
    return config_in_setup ? 2 : config_running > 0;
}

// call the function under its nargs arguments; 0, or -1 (notified)
static s32 config_pcall(s32 nargs, s32 nresults)
{
    s32 base = lua_gettop(config_lua) - nargs;
    lua_pushcfunction(config_lua, config_traceback);
    lua_insert(config_lua, base);
    config_running++;
    s32 r = lua_pcall(config_lua, nargs, nresults, base);
    config_running--;
    lua_remove(config_lua, base);
    if (r)
    {
        const char *msg = lua_tostring(config_lua, -1);
        LOG("lua: %s", msg ? msg : "?");
        // the first line on the bar; the whole traceback in the log
        char first[256];
        snprintf(first, sizeof first, "%s", msg ? msg : "lua error");
        char *nl = strchr(first, '\n');
        if (nl)
        {
            *nl = 0;
        }
        notify(true, "%s", first);
        fail("%s", first); // (for a caller that reports it: the message, not "failed")
        lua_pop(config_lua, 1);
        return -1;
    }
    return 0;
}

static void config_unref(s32 ref)
{
    if (config_lua && ref > 0)
    {
        luaL_unref(config_lua, LUA_REGISTRYINDEX, ref);
    }
}

static s32 config_call_ref(s32 ref, const char *arg)
{
    if (!config_lua || ref <= 0)
    {
        fail("the Lua function is gone (init.lua was read again)");
        return -1;
    }
    lua_rawgeti(config_lua, LUA_REGISTRYINDEX, ref);
    s32 n = 0;
    if (arg)
    {
        lua_pushstring(config_lua, arg), n = 1;
    }
    return config_pcall(n, 0);
}

static void config_push_tab(s32 i)
{
    const Tab *w = &app.tabs[i];
    char buf[160];
    lua_createtable(config_lua, 0, 4);
    lua_pushstring(config_lua, w->id);
    lua_setfield(config_lua, -2, "id");
    lua_pushstring(config_lua, tab_name(w, buf, sizeof buf));
    lua_setfield(config_lua, -2, "name");
    lua_pushinteger(config_lua, i + app.opt.tab_base_index);
    lua_setfield(config_lua, -2, "index");
    lua_pushboolean(config_lua, !strcmp(w->id, app.active_tab));
    lua_setfield(config_lua, -2, "active");
}

// the string a Lua function returns, in the arena (NULL: none, or it failed)
static char *config_call_string(Arena *arena, s32 ref, const char *window_id)
{
    if (!config_lua || ref <= 0)
    {
        return NULL;
    }
    lua_rawgeti(config_lua, LUA_REGISTRYINDEX, ref);
    s32 n = 0;
    if (window_id)
    {
        for (s32 i = 0; i < app.tab_count; i++)
        {
            if (!strcmp(app.tabs[i].id, window_id))
            {
                config_push_tab(i), n = 1;
            }
        }
    }
    if (config_pcall(n, 1))
    {
        return NULL;
    }
    char *s = lua_isstring(config_lua, -1) ? arena_copy_text(arena, lua_tostring(config_lua, -1)) : NULL;
    lua_pop(config_lua, 1);
    return s;
}

// a user's command: its function gets {name, args, fargs, bang}, as Neovim's
static s32 config_user_command(s32 ref, s32 argc, char **argv, bool bang)
{
    if (!config_lua)
    {
        return -1;
    }
    lua_rawgeti(config_lua, LUA_REGISTRYINDEX, ref);
    lua_createtable(config_lua, 0, 4);
    lua_pushstring(config_lua, argv[0]);
    lua_setfield(config_lua, -2, "name");
    lua_pushboolean(config_lua, bang);
    lua_setfield(config_lua, -2, "bang");
    lua_createtable(config_lua, argc - 1, 0);
    Buffer args = {0};
    for (s32 i = 1; i < argc; i++)
    {
        lua_pushstring(config_lua, argv[i]);
        lua_rawseti(config_lua, -2, i);
        if (i > 1)
        {
            buffer_append_byte(&args, ' ');
        }
        buffer_append_text(&args, argv[i]);
    }
    lua_setfield(config_lua, -2, "fargs");
    lua_pushstring(config_lua, args.p ? (char *)args.p : "");
    lua_setfield(config_lua, -2, "args");
    buffer_free(&args);
    return config_pcall(1, 0);
}

// the table an autocmd gets: { event = name, session = id, and what the event is about }
static void config_push_autocmd_args(const char *event, const AutocmdArgs *args)
{
    lua_createtable(config_lua, 0, 8);
    lua_pushstring(config_lua, event), lua_setfield(config_lua, -2, "event");
    lua_pushstring(config_lua, args && args->session[0] ? args->session : app.session_id);
    lua_setfield(config_lua, -2, "session");
    if (!args)
    {
        return;
    }
    const struct
    {
        const char *name, *value;
    } fields[] = {{"tab", args->tab},     {"buffer", args->pane}, {"buffertype", args->buffertype},
                  {"theme", args->theme}, {"mode", args->mode},   {"client", args->client}};
    for (u64 i = 0; i < array_count(fields); i++)
    {
        if (fields[i].value[0])
        {
            lua_pushstring(config_lua, fields[i].value), lua_setfield(config_lua, -2, fields[i].name);
        }
    }
    if (args->has_exit_code)
    {
        lua_pushinteger(config_lua, args->exit_code), lua_setfield(config_lua, -2, "exit_code");
    }
}

// each autocmd of the event, given a table of what it's about (as Neovim's args)
static void config_emit_with(const char *event, const AutocmdArgs *args)
{
    tutor_note(event); // (an exercise may wait for it)
    if (!config_lua)
    {
        return;
    }
    lua_getfield(config_lua, LUA_REGISTRYINDEX, AUTOCMDS);
    s32 last_id = config_autocmd_last_id; // (one an autocmd adds waits for the next event: no endless emit)
    for (s32 id = 1; id <= last_id; id++)
    {
        lua_rawgeti(config_lua, -1, id);
        if (!lua_istable(config_lua, -1))
        {
            lua_pop(config_lua, 1);
            continue;
        }
        lua_getfield(config_lua, -1, "event");
        const char *name = lua_tostring(config_lua, -1); // (NULL: the table was changed from Lua)
        bool match = name && !strcmp(name, event);
        lua_pop(config_lua, 1);
        if (match)
        {
            clear_error(); // (a call from Lua's side starts clean)
            lua_getfield(config_lua, -1, "fn");
            config_push_autocmd_args(event, args);
            config_pcall(1, 0);
            clear_error(); // (notified)
        }
        lua_pop(config_lua, 1);
    }
    lua_pop(config_lua, 1);
}

static void config_emit(const char *event)
{
    config_emit_with(event, NULL);
}

// events waiting for app_tick. A pane's bells are one a tick (a program can ring them without end, and they would
// crowd out the rest); past 256 a flood keeps the first: an autocmd isn't a log.
static struct
{
    char event[32];
    AutocmdArgs args;
} config_emit_queue[256];
static s32 config_emit_queue_count;
static bool config_emit_queue_running;

static bool config_autocmd_args_equal(const AutocmdArgs *a, const AutocmdArgs *b)
{
    return !strcmp(a->session, b->session) && !strcmp(a->tab, b->tab) && !strcmp(a->pane, b->pane) &&
           !strcmp(a->buffertype, b->buffertype) && !strcmp(a->theme, b->theme) && !strcmp(a->mode, b->mode) &&
           !strcmp(a->client, b->client) && a->has_exit_code == b->has_exit_code && a->exit_code == b->exit_code;
}

static void config_emit_later(const char *event, const AutocmdArgs *args)
{
    AutocmdArgs queued = args ? *args : (AutocmdArgs){0};
    if (!queued.session[0])
    { // (the session it happened in, not the one shown when it runs)
        copy_text(queued.session, sizeof queued.session, app.session_id);
    }
    for (s32 i = 0; !strcmp(event, "bell") && i < config_emit_queue_count; i++)
    {
        if (!strcmp(config_emit_queue[i].event, event) &&
            config_autocmd_args_equal(&config_emit_queue[i].args, &queued))
        {
            return;
        }
    }
    if (config_emit_queue_count == (s32)array_count(config_emit_queue))
    {
        return;
    }
    copy_text(config_emit_queue[config_emit_queue_count].event, sizeof config_emit_queue[0].event, event);
    config_emit_queue[config_emit_queue_count++].args = queued;
}

static void config_emit_queued(void)
{
    if (config_emit_queue_running)
    {
        return; // (an autocmd that ticks again: the outer loop runs what was queued)
    }
    config_emit_queue_running = true;
    for (s32 i = 0; i < config_emit_queue_count; i++)
    {                                                 // (an autocmd that queues another: it runs in this loop too)
        AutocmdArgs args = config_emit_queue[i].args; // (copies: what an autocmd queues can't change them)
        char event[32];
        copy_text(event, sizeof event, config_emit_queue[i].event);
        config_emit_with(event, &args);
    }
    config_emit_queue_count = 0;
    config_emit_queue_running = false;
}

static s32 config_run(const char *code)
{
    if (!config_lua)
    {
        fail("Lua isn't running");
        return -1;
    }
    if (luaL_loadbuffer(config_lua, code, strlen(code), "=(command)"))
    {
        fail("%s", lua_tostring(config_lua, -1));
        lua_pop(config_lua, 1);
        return -1;
    }
    s32 top = lua_gettop(config_lua) - 1;
    if (config_pcall(0, LUA_MULTRET))
    {
        return 0; // (notified)
    }
    if (lua_gettop(config_lua) > top)
    { // show what it returned, like :lua =
        lua_getglobal(config_lua, "tostring");
        lua_pushvalue(config_lua, top + 1);
        if (!config_pcall(1, 1))
        { // (tostring can fail: a __tostring that errors, or none)
            const char *s = lua_tostring(config_lua, -1);
            notify(false, "%s", s ? s : "?");
        }
    }
    lua_settop(config_lua, top);
    return 0;
}

// A new state: the rextty module, then init.lua (unless --clean).
static void config_setup(void)
{
    config_lua = luaL_newstate();
    if (!config_lua)
    {
        die("out of memory");
    }
    config_generation++;
    config_arena = arena_create(16 * 1024);
    luaL_openlibs(config_lua);
    lua_newtable(config_lua);
    lua_setfield(config_lua, LUA_REGISTRYINDEX, AUTOCMDS);
    lua_newtable(config_lua);
    lua_setfield(config_lua, LUA_REGISTRYINDEX, THEMES);
    config_autocmd_last_id = 0;
    lua_pushcfunction(config_lua, lua_api_print);
    lua_setglobal(config_lua, "print");

    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg == '/')
    { // (relative: ignored, as XDG says)
        snprintf(config_dir, sizeof config_dir, "%s/rextty", xdg);
    }
    else
    {
        snprintf(config_dir, sizeof config_dir, "%s/.config/rextty", home ? home : "");
    }

    lua_api_open();
    if (app_clean)
    {
        return; // (--clean: the module and the defaults, none of the user's files)
    }

    // require() finds modules in <config>/lua, like Neovim, and none in the folder rextty was started in (LuaJIT's
    // "./?.lua": it can be anyone's)
    lua_getglobal(config_lua, "package");
    lua_getfield(config_lua, -1, "cpath");
    luaL_gsub(config_lua, lua_tostring(config_lua, -1), "./?.so;", "");
    lua_setfield(config_lua, -3, "cpath");
    lua_pop(config_lua, 1);
    lua_getfield(config_lua, -1, "path");
    luaL_gsub(config_lua, lua_tostring(config_lua, -1), "./?.lua;", "");
    lua_replace(config_lua, -2);
    lua_pushfstring(config_lua, "%s/lua/?.lua;%s/lua/?/init.lua;%s", config_dir, config_dir,
                    lua_tostring(config_lua, -1));
    lua_setfield(config_lua, -3, "path");
    lua_pop(config_lua, 2);

    char path[1100];
    snprintf(path, sizeof path, "%s/init.lua", config_dir);
    FILE *f = fopen(path, "r");
    if (!f)
    {
        return; // (no config: the defaults)
    }
    fclose(f);
    if (luaL_loadfile(config_lua, path))
    {
        notify(true, "init.lua: %s", lua_tostring(config_lua, -1));
        lua_pop(config_lua, 1);
        return;
    }
    config_in_setup = true;
    config_pcall(0, 0);
    config_in_setup = false;
}

// the state closes: every reference into it goes first
static void config_teardown(void)
{
    if (!config_lua)
    {
        return;
    }
    // the references die with the state
    async_clear();
    keymap_forget_lua_refs();
    app.opt.bar_right_ref = app.opt.tab_title_ref = 0;
    lua_api_free_user_commands();
    lua_close(config_lua);
    config_lua = NULL;
    arena_release(config_arena);
    config_arena = NULL;
}
