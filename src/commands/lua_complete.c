// :lua's completion: what can follow the dotted name at the cursor (rextty.pa<tab>), from the running Lua.

static const char *const keywords[] = {"and", "break",    "do",     "else", "elseif", "end",   "false",
                                       "for", "function", "if",     "in",   "local",  "nil",   "not",
                                       "or",  "repeat",   "return", "then", "true",   "until", "while"};

static bool lua_api_identifier(const char *s)
{
    if (!*s || isdigit((u8)*s))
    {
        return false;
    }
    for (; *s; s++)
    {
        if (!isalnum((u8)*s) && *s != '_')
        {
            return false;
        }
    }
    return true;
}

// what a value is, shortly: function, table, or the value itself
static void lua_api_describe(lua_State *l, s32 idx, char *out, u64 n)
{
    switch (lua_type(l, idx))
    {
        case LUA_TNUMBER:
            snprintf(out, n, "%g", lua_tonumber(l, idx));
            break;
        case LUA_TBOOLEAN:
            snprintf(out, n, "%s", lua_toboolean(l, idx) ? "true" : "false");
            break;
        case LUA_TSTRING:
            snprintf(out, n, "\"%.40s\"", lua_tostring(l, idx));
            break;
        default:
            snprintf(out, n, "%s", luaL_typename(l, idx));
    }
}

// a name Lua completion offers, and what it is
typedef struct
{
    char *name, *desc;
} LuaName;

static s32 lua_api_by_name(const void *a, const void *b)
{
    return strcmp(((const LuaName *)a)->name, ((const LuaName *)b)->name);
}

static u64 lua_api_complete(const char *line, u64 cur)
{
    u64 s = cur;
    while (s > 0 && (isalnum((u8)line[s - 1]) || strchr("_.:", line[s - 1])))
    {
        s--;
    }
    u64 word = cur;
    while (word > s && line[word - 1] != '.' && line[word - 1] != ':')
    {
        word--;
    }
    if (!config_lua)
    {
        return word;
    }
    const char *prefix = line + word;
    u64 plen = cur - word;
    s32 top = lua_gettop(config_lua);
    lua_pushvalue(config_lua, LUA_GLOBALSINDEX);
    bool proxy = false; // (rextty.opt: its fields aren't in it)
    for (u64 a = s; a < word;)
    { // down the dotted name
        u64 e = a;
        while (e < word && line[e] != '.' && line[e] != ':')
        {
            e++;
        }
        if (!lua_istable(config_lua, -1) || e == a || proxy)
        {
            lua_settop(config_lua, top);
            return word;
        }
        lua_pushlstring(config_lua, line + a, e - a);
        lua_rawget(config_lua, -2);
        lua_remove(config_lua, -2);
        if (lua_istable(config_lua, -1) && lua_getmetatable(config_lua, -1))
        { // (a proxy: an __index function)
            lua_pushliteral(config_lua, "__index");
            lua_rawget(config_lua, -2); // (raw: nothing of the user's runs outside pcall)
            proxy = lua_tocfunction(config_lua, -1) == options_get;
            lua_pop(config_lua, 2);
        }
        a = e + 1;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    LuaName *names = NULL;
    s32 n = 0, capacity = 0;
#define ADD(name, desc)                                                                                                \
    (*arena_array_push(scratch.arena, names, n, capacity) =                                                            \
         (LuaName){arena_copy_text(scratch.arena, name), arena_copy_text(scratch.arena, desc)})
    if (proxy)
    {
        for (s32 i = 0; options_name(i); i++)
        {
            ADD(options_name(i), "option");
        }
    }
    else if (lua_istable(config_lua, -1))
    {
        lua_pushnil(config_lua);
        while (lua_next(config_lua, -2))
        {
            if (lua_type(config_lua, -2) == LUA_TSTRING)
            {
                const char *k = lua_tostring(config_lua, -2);
                if (lua_api_identifier(k) && (k[0] != '_' || (plen && prefix[0] == '_')))
                { // (_G, _VERSION: when asked)
                    char d[64];
                    lua_api_describe(config_lua, -1, d, sizeof d);
                    ADD(k, d);
                }
            }
            lua_pop(config_lua, 1);
        }
    }
    if (word == s) // (a name of its own: Lua's words too)
    {
        for (u64 i = 0; i < array_count(keywords); i++)
        {
            ADD(keywords[i], "keyword");
        }
    }
#undef ADD
    lua_settop(config_lua, top);
    // alphabetical (the minibuffer keeps the order while nothing is typed); the descriptions follow
    if (n)
    {
        qsort(names, (u64)n, sizeof *names, lua_api_by_name); // (a big table: it runs at each key)
    }
    for (s32 i = 0; i < n; i++)
    {
        picker_complete_add(names[i].name, names[i].desc);
    }
    scratch_end(scratch);
    return word;
}
