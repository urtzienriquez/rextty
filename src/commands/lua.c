// Configuration in Lua (LuaJIT): ~/.config/rextty/init.lua and the `rextty`
// module, shaped after Neovim's API (keymap.set, opt, ui.select, ...).

static lua_State *config_lua;
static Arena *config_arena; // as long as the Lua state: what the config made (its commands)
static char config_dir[1024];

static lua_State *config_state(void)
{
    return config_lua;
}

#define THEMES "rextty.themes" // registry: name -> a table of colours (rextty.theme.set)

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

#define CONFIG_DEPTH_MAX 50

static s32 config_try(s32 nargs, s32 nresults)
{
    if (config_running >= CONFIG_DEPTH_MAX)
    { // (a command that runs itself, as one that wraps :close under its name: the C stack would end)
        lua_pop(config_lua, nargs + 1);
        clear_error();
        fail("functions that run each other without end");
        return -1;
    }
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
        char first[512];
        snprintf(first, sizeof first, "%s", msg ? msg : "lua error");
        char *nl = strchr(first, '\n');
        if (nl)
        {
            *nl = 0;
        }
        clear_error(); // (what failed inside is in Lua's message)
        fail("%s", first);
        lua_pop(config_lua, 1);
        return -1;
    }
    return 0;
}

static s32 config_pcall(s32 nargs, s32 nresults)
{
    s32 result = config_try(nargs, nresults);
    if (result)
    { // (it stays, for a caller that reports it: the message, not "failed")
        notify(true, "%s", error_message());
    }
    return result;
}

static void config_unref(s32 ref)
{
    if (config_lua && ref > 0)
    {
        luaL_unref(config_lua, LUA_REGISTRYINDEX, ref);
    }
}

static s32 config_call_ref(s32 ref)
{
    if (!config_lua || ref <= 0)
    {
        fail("the Lua function is gone (init.lua was read again)");
        return -1;
    }
    lua_rawgeti(config_lua, LUA_REGISTRYINDEX, ref);
    return config_pcall(0, 0);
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
static s32 config_user_command(s32 ref, const Args *a)
{
    if (!config_lua)
    {
        return -1;
    }
    lua_rawgeti(config_lua, LUA_REGISTRYINDEX, ref);
    lua_createtable(config_lua, 0, 4);
    lua_pushstring(config_lua, a->argv[0]);
    lua_setfield(config_lua, -2, "name");
    lua_pushboolean(config_lua, a->bang);
    lua_setfield(config_lua, -2, "bang");
    lua_createtable(config_lua, a->argc - 1, 0);
    for (s32 i = 1; i < a->argc; i++)
    {
        lua_pushstring(config_lua, a->argv[i]);
        lua_rawseti(config_lua, -2, i);
    }
    lua_setfield(config_lua, -2, "fargs");
    lua_pushstring(config_lua, a->rest ? a->rest : ""); // (as typed)
    lua_setfield(config_lua, -2, "args");
    return config_pcall(1, 0);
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
    lua_setfield(config_lua, LUA_REGISTRYINDEX, THEMES);
    autocmd_forget_all();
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
    mapping_forget_functions();
    app.opt.bar_right_ref = app.opt.tab_title_ref = 0;
    lua_api_free_user_commands();
    lua_close(config_lua);
    config_lua = NULL;
    arena_release(config_arena);
    config_arena = NULL;
}
