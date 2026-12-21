// The rextty module: what init.lua and :lua can call (rextty.cmd, keymap, command, autocmd, action, session, tab, pane,
// ui, opt).

static s32 lua_api_cmd(lua_State *l)
{
    const char *line = luaL_checkstring(l, 1);
    if (command_run(line))
    {
        char err[512];
        take_error(err, sizeof err);
        lua_pushnil(l);
        lua_pushstring(l, err);
        return 2;
    }
    lua_pushboolean(l, 1);
    return 1;
}

static void lua_api_keymap_changed(void)
{
    if (!config_in_setup)
    {
        keymap_fetch();
    }
}

// table[key] if it's a string, else NULL. (The table keeps the string alive; a
// number converted with lua_tostring would die with its stack slot.)
static const char *lua_api_string_field(lua_State *l, s32 t, const char *key)
{
    lua_getfield(l, t, key);
    const char *v = lua_type(l, -1) == LUA_TSTRING ? lua_tostring(l, -1) : NULL;
    lua_pop(l, 1);
    return v;
}

// a Lua value as JSON (tables with 1..n are arrays)
static void lua_api_to_json(lua_State *l, s32 idx, Buffer *b, s32 depth)
{
    if (idx < 0)
    {
        idx = lua_gettop(l) + idx + 1;
    }
    switch (lua_type(l, idx))
    {
        case LUA_TBOOLEAN:
            buffer_append_text(b, lua_toboolean(l, idx) ? "true" : "false");
            break;
        case LUA_TNUMBER: {
            f64 d = lua_tonumber(l, idx);
            if (!isfinite(d))
            {
                buffer_append_text(b, "null"); // (JSON has no inf or nan)
            }
            else if (d < 1e15 && d > -1e15 && d == (f64)(s64)d)
            {
                buffer_printf(b, "%" PRId64, (s64)d);
            }
            else
            {
                buffer_printf(b, "%.17g", d);
            }
            break;
        }
        case LUA_TSTRING: {
            u64 n;
            const char *str = lua_tolstring(l, idx, &n);
            json_quote(b, str, n);
            break;
        }
        case LUA_TTABLE: {
            if (depth > 32)
            {
                buffer_append_text(b, "null");
                break;
            }
            u64 n = lua_objlen(l, idx);
            if (n > 0)
            {
                buffer_append_byte(b, '[');
                for (u64 i = 1; i <= n; i++)
                {
                    if (i > 1)
                    {
                        buffer_append_byte(b, ',');
                    }
                    lua_rawgeti(l, idx, (s32)i);
                    lua_api_to_json(l, -1, b, depth + 1);
                    lua_pop(l, 1);
                }
                buffer_append_byte(b, ']');
                break;
            }
            buffer_append_byte(b, '{');
            bool first = true;
            lua_pushnil(l);
            while (lua_next(l, idx))
            {
                if (lua_type(l, -2) == LUA_TSTRING)
                {
                    if (!first)
                    {
                        buffer_append_byte(b, ',');
                    }
                    first = false;
                    json_quote_str(b, lua_tostring(l, -2));
                    buffer_append_byte(b, ':');
                    lua_api_to_json(l, -1, b, depth + 1);
                }
                lua_pop(l, 1);
            }
            buffer_append_byte(b, '}');
            break;
        }
        default:
            buffer_append_text(b, "null");
    }
}

// NORMAL mode's text keys: modes NULL ("copy": where the command makes sense) or "n", "v", "o"
static void lua_api_set_normal(lua_State *l, const char *lhs, const char *desc, const char *modes)
{
    s32 ref = 0;
    if (lua_isfunction(l, 3))
    {
        lua_pushvalue(l, 3);
        ref = luaL_ref(l, LUA_REGISTRYINDEX);
    }
    const char *rhs = ref ? NULL : luaL_checkstring(l, 3);
    if (modes ? normal_map_set_modes(modes, lhs, rhs, ref, desc) : normal_map_set(lhs, rhs, ref, desc))
    {
        if (ref)
        {
            config_unref(ref);
        }
        char err[512];
        take_error(err, sizeof err);
        luaL_error(l, "%s", err);
    }
}

// the text side's modes for a keymap mode ("v" -> "v"), or NULL if it isn't one of them
static const char *lua_api_normal_modes(const char *mode)
{
    if (!strcmp(mode, "v") || !strcmp(mode, "x") || !strcmp(mode, "visual"))
    {
        return "v";
    }
    if (!strcmp(mode, "o"))
    {
        return "o";
    }
    return NULL;
}

// opts.pane (at idx): the key is the focused pane's own (|paneplugin|)
static bool lua_api_is_pane_key(lua_State *l, s32 idx)
{
    if (!lua_istable(l, idx))
    {
        return false;
    }
    lua_getfield(l, idx, "pane");
    bool pane = lua_toboolean(l, -1);
    lua_pop(l, 1);
    return pane;
}

// a pane's own keys are NORMAL mode's: its modes for a keymap mode, or a Lua error
static const char *lua_api_pane_modes(lua_State *l, const char *what, const char *mode)
{
    const char *modes = !strcmp(mode, "n") || !strcmp(mode, "normal") ? "n" : lua_api_normal_modes(mode);
    if (!modes)
    {
        luaL_error(l, "%s: a pane's own keys are NORMAL mode's: n, v or o (not \"%s\")", what, mode);
    }
    if (!app.focused[0])
    {
        luaL_error(l, "%s: no pane is focused", what);
    }
    return modes;
}

// rextty.keymap.set(mode, lhs, rhs, { pane = true }): a key of the focused pane only
static void lua_api_set_pane(lua_State *l, const char *mode, const char *lhs, const char *desc)
{
    const char *modes = lua_api_pane_modes(l, "keymap.set", mode);
    s32 ref = 0;
    if (lua_isfunction(l, 3))
    {
        lua_pushvalue(l, 3);
        ref = luaL_ref(l, LUA_REGISTRYINDEX);
    }
    if (normal_map_set_pane(app.focused, modes, lhs, ref ? NULL : luaL_checkstring(l, 3), ref, desc))
    {
        config_unref(ref);
        char err[512];
        take_error(err, sizeof err);
        luaL_error(l, "keymap.set: %s", err);
    }
}

static void lua_api_set_one(lua_State *l, const char *mode)
{
    const char *lhs = luaL_checkstring(l, 2);
    const char *desc = NULL;
    if (lua_api_is_pane_key(l, 4))
    {
        lua_api_set_pane(l, mode, lhs, lua_api_string_field(l, 4, "desc"));
        return;
    }
    const char *cm = lua_api_normal_modes(mode);
    bool normal = !strcmp(mode, "n") || !strcmp(mode, "normal");
    // NORMAL mode's text keys: "v", "o", or "n" with a text command ("next-word")
    bool is_text_command = lua_type(l, 3) == LUA_TSTRING && normal_is_command(lua_tostring(l, 3));
    if (cm && lua_type(l, 3) == LUA_TSTRING && !is_text_command)
    { // (the text side runs its own commands only)
        luaL_error(l, "keymap.set: in mode %s, the right side is a NORMAL command (:normalcommands) or a function",
                   mode);
    }
    if (!cm && !normal && is_text_command && !command_find(lua_tostring(l, 3)))
    {
        luaL_error(l, "keymap.set: %s is a NORMAL command: map it in mode n, v or o", lua_tostring(l, 3));
    }
    if (cm || (normal && is_text_command))
    {
        if (lua_istable(l, 4))
        {
            desc = lua_api_string_field(l, 4, "desc");
        }
        lua_api_set_normal(l, lhs, desc, cm ? cm : "n");
        return;
    }
    if (lua_istable(l, 4))
    {
        desc = lua_api_string_field(l, 4, "desc");
    }
    s32 ref = 0;
    s32 r;
    if (lua_isfunction(l, 3))
    {
        lua_pushvalue(l, 3);
        ref = luaL_ref(l, LUA_REGISTRYINDEX);
        char a[48];
        snprintf(a, sizeof a, "{\"ref\":%d}", ref);
        r = keymap_user_set(mode, lhs, "rextty.lua", a, ref, desc);
    }
    else
    {
        // a command line (commands have no dots: a dotted name is an action, run with :action)
        const char *rhs = luaL_checkstring(l, 3);
        const char *line = rhs + strspn(rhs, ": ");
        u64 name_size = strcspn(line, " ");
        if (memchr(line, '.', name_size))
        { // (luaL_error knows no %.*s)
            char message[512];
            snprintf(message, sizeof message, "keymap.set: %.*s is no command (an action is bound as \":action %s\")",
                     (s32)name_size, line, line);
            luaL_error(l, "%s", message);
        }
        Buffer c = {0};
        buffer_append_text(&c, "{\"command\":");
        json_quote_str(&c, line);
        buffer_append_byte(&c, '}');
        r = keymap_user_set(mode, lhs, "rextty.cmd", (char *)c.p, 0, desc);
        buffer_free(&c);
    }
    if (r)
    {
        if (ref)
        {
            config_unref(ref);
        }
        char err[512];
        take_error(err, sizeof err);
        luaL_error(l, "%s", err);
    }
}

static void lua_api_del_one(lua_State *l, const char *mode)
{
    const char *lhs = luaL_checkstring(l, 2), *cm = lua_api_normal_modes(mode);
    if (lua_api_is_pane_key(l, 3))
    {
        if (!normal_map_del_pane(app.focused, lua_api_pane_modes(l, "keymap.del", mode), lhs))
        {
            luaL_error(l, "keymap.del: the pane has no key %s of its own in mode %s", lhs, mode);
        }
        return;
    }
    if (cm)
    {
        normal_map_del_modes(cm, lhs);
    }
    else if (((strcmp(mode, "n") && strcmp(mode, "normal")) || !normal_map_del_modes("n", lhs)) &&
             keymap_user_del(mode, lhs))
    {
        char err[512];
        take_error(err, sizeof err);
        luaL_error(l, "%s", err);
    }
}

// modes: a string or a list of strings; fn for each
static void lua_api_each_mode(lua_State *l, s32 idx, void (*fn)(lua_State *, const char *mode))
{
    if (lua_type(l, idx) == LUA_TTABLE)
    {
        s32 n = (s32)lua_objlen(l, idx);
        for (s32 i = 1; i <= n; i++)
        {
            lua_rawgeti(l, idx, i);
            const char *m = luaL_checkstring(l, -1);
            fn(l, m);
            lua_pop(l, 1);
        }
    }
    else
    {
        fn(l, luaL_checkstring(l, idx));
    }
}

// rextty.keymap.group(mode, lhs, name): the clue box shows "+name" for keys that start with lhs
static s32 lua_api_keymap_group(lua_State *l)
{
    const char *lhs = luaL_checkstring(l, 2), *name = luaL_checkstring(l, 3);
    if (lua_type(l, 1) == LUA_TTABLE)
    {
        s32 n = (s32)lua_objlen(l, 1);
        for (s32 i = 1; i <= n; i++)
        {
            lua_rawgeti(l, 1, i);
            clue_group_set(luaL_checkstring(l, -1), lhs, name);
            lua_pop(l, 1);
        }
    }
    else
    {
        clue_group_set(luaL_checkstring(l, 1), lhs, name);
    }
    return 0;
}

// rextty.keymap.set(mode, lhs, rhs, opts): mode "n"/"normal" (NORMAL), "t"/"terminal"
// (TERMINAL), "" (every mode), "v"/"x"/"visual" (selecting), "o" (after y), a list of
// those, or a Rex mode; lhs in Neovim notation ("<leader>aa", "gx", "<C-w>v"); rhs a
// command line (":tabnew" or "tabnew"), a NORMAL-mode text command ("next-word"), or a
// function
static s32 lua_api_keymap_set(lua_State *l)
{
    clear_error();
    luaL_checkstring(l, 2);
    if (!lua_isfunction(l, 3))
    {
        luaL_checkstring(l, 3);
    }
    lua_api_each_mode(l, 1, lua_api_set_one);
    if (!lua_api_is_pane_key(l, 4))
    { // (a pane's own keys are rextty's alone: Rex's keymap stays as it is)
        lua_api_keymap_changed();
    }
    return 0;
}

static s32 lua_api_keymap_del(lua_State *l)
{
    clear_error();
    lua_api_each_mode(l, 1, lua_api_del_one);
    if (!lua_api_is_pane_key(l, 3))
    {
        lua_api_keymap_changed();
    }
    return 0;
}

// every binding, as Rex resolved it (the Rex init.lua's included)
static s32 lua_api_keymap_list(lua_State *l)
{
    lua_newtable(l);
    s32 k = 1;
    for (s32 i = 0; i < keymap_count(); i++)
    {
        KeymapInfo info;
        if (!keymap_get(i, &info))
        {
            continue;
        }
        lua_createtable(l, 0, 7);
        lua_pushstring(l, info.keys);
        lua_setfield(l, -2, "keys");
        Buffer line = {0};
        if (!strcmp(info.action, "rextty.cmd") && action_command_line(info.action, info.args, &line))
        { // (what it runs, as it was bound: a command line)
            lua_pushstring(l, (char *)line.p), lua_setfield(l, -2, "command");
        }
        else if (strcmp(info.action, "rextty.lua"))
        { // (a function is its callback, below; anything else one of Rex's actions)
            lua_pushstring(l, info.action), lua_setfield(l, -2, "action");
            if (info.args)
            {
                lua_pushstring(l, info.args), lua_setfield(l, -2, "args");
            }
        }
        buffer_free(&line);
        if (info.mode)
        {
            lua_pushstring(l, info.mode), lua_setfield(l, -2, "mode");
        }
        if (info.source)
        {
            lua_pushstring(l, info.source), lua_setfield(l, -2, "source");
        }
        if (info.desc)
        {
            lua_pushstring(l, info.desc), lua_setfield(l, -2, "desc");
        }
        if (info.lua_ref)
        {
            lua_rawgeti(l, LUA_REGISTRYINDEX, info.lua_ref), lua_setfield(l, -2, "callback");
        }
        lua_pushboolean(l, info.ok);
        lua_setfield(l, -2, "active");
        lua_rawseti(l, -2, k++);
    }
    return 1;
}

// rextty.action.run(name, args): perform an action (rextty's or the server's)
static s32 lua_api_action_run(lua_State *l)
{
    const char *name = luaL_checkstring(l, 1);
    Buffer args = {0};
    if (!lua_isnoneornil(l, 2))
    {
        lua_api_to_json(l, 2, &args, 0);
    }
    action_run(name, args.len ? (char *)args.p : NULL, "api");
    buffer_free(&args);
    return 0;
}

// rextty.action.list(): every action, rextty's then the server's, as {name, title}
static s32 lua_api_action_list(lua_State *l)
{
    lua_newtable(l);
    s32 k = 1;
    for (s32 i = 0;; i++)
    {
        const char *title, *name = action_at(i, &title);
        if (!name)
        {
            break;
        }
        if (action_hidden(name))
        {
            continue;
        }
        lua_createtable(l, 0, 2);
        lua_pushstring(l, name), lua_setfield(l, -2, "name");
        lua_pushstring(l, title), lua_setfield(l, -2, "title");
        lua_rawseti(l, -2, k++);
    }
    for (s32 i = 0; i < keymap_server_actions(); i++)
    {
        const char *name, *title, *kind;
        if (!keymap_server_action(i, &name, &title, &kind) || action_hidden(name) || action_find(name))
        {
            continue;
        }
        lua_createtable(l, 0, 2);
        lua_pushstring(l, name), lua_setfield(l, -2, "name");
        lua_pushstring(l, title ? title : ""), lua_setfield(l, -2, "title");
        lua_rawseti(l, -2, k++);
    }
    return 1;
}

// rextty.command.set(name, fn, opts): a command of your own (opts.desc: its help)
static s32 lua_api_command_set(lua_State *l)
{
    const char *name = luaL_checkstring(l, 1);
    luaL_checktype(l, 2, LUA_TFUNCTION);
    if (!*name || strchr(name, ' '))
    {
        return luaL_error(l, "bad command name '%s'", name);
    }
    const char *desc = NULL;
    if (lua_istable(l, 3))
    {
        desc = lua_api_string_field(l, 3, "desc");
    }
    lua_pushvalue(l, 2);
    s32 ref = luaL_ref(l, LUA_REGISTRYINDEX);
    for (s32 i = 0; i < app.user_command_count; i++)
    {
        if (strcmp(app.user_commands[i].name, name) != 0)
        {
            continue;
        }
        config_unref(app.user_commands[i].lua_ref);
        app.user_commands[i].lua_ref = ref;
        app.user_commands[i].desc = arena_copy_text(config_arena, desc);
        return 0;
    }
    *arena_array_push(config_arena, app.user_commands, app.user_command_count, app.user_command_capacity) =
        (UserCommand){arena_copy_text(config_arena, name), ref, arena_copy_text(config_arena, desc)};
    return 0;
}

static s32 lua_api_command_del(lua_State *l)
{
    const char *name = luaL_checkstring(l, 1);
    for (s32 i = 0; i < app.user_command_count; i++)
    {
        if (strcmp(app.user_commands[i].name, name) != 0)
        {
            continue;
        }
        config_unref(app.user_commands[i].lua_ref);
        app.user_commands[i] = app.user_commands[--app.user_command_count];
        break;
    }
    return 0;
}

// rextty.command.list(): your commands, as {name, desc}
static s32 lua_api_command_list(lua_State *l)
{
    lua_createtable(l, app.user_command_count, 0);
    for (s32 i = 0; i < app.user_command_count; i++)
    {
        lua_createtable(l, 0, 2);
        lua_pushstring(l, app.user_commands[i].name), lua_setfield(l, -2, "name");
        lua_pushstring(l, app.user_commands[i].desc ? app.user_commands[i].desc : ""), lua_setfield(l, -2, "desc");
        lua_rawseti(l, -2, i + 1);
    }
    return 1;
}

// (their memory goes with the config arena)
static void lua_api_free_user_commands(void)
{
    app.user_commands = NULL;
    app.user_command_count = app.user_command_capacity = 0;
}

// --- state ------------------------------------------------------------------

static s32 lua_api_session_list(lua_State *l)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 n = session_list(scratch.arena, &v);
    if (n < 0)
    { // (luaL_error doesn't return: end the scope first)
        scratch_end(scratch);
        clear_error();
        return luaL_error(l, "can't list the sessions");
    }
    lua_createtable(l, n, 0);
    for (s32 i = 0; i < n; i++)
    {
        lua_createtable(l, 0, 3);
        lua_pushstring(l, v[i].id);
        lua_setfield(l, -2, "id");
        lua_pushstring(l, v[i].label);
        lua_setfield(l, -2, "name");
        lua_pushboolean(l, !strcmp(v[i].id, app.session_id));
        lua_setfield(l, -2, "current");
        lua_rawseti(l, -2, i + 1);
    }
    scratch_end(scratch);
    return 1;
}

static s32 lua_api_session_current(lua_State *l)
{
    lua_createtable(l, 0, 2);
    lua_pushstring(l, app.session_id);
    lua_setfield(l, -2, "id");
    lua_pushstring(l, app.session_label);
    lua_setfield(l, -2, "name");
    return 1;
}

// rextty.server.list(): this machine's server and the hosts of its host list, each {name, address, local, current}
static s32 lua_api_server_list(lua_State *l)
{
    ArenaTemp scratch = scratch_begin(NULL);
    ServerHost *hosts;
    s32 count = servers_list(scratch.arena, &hosts);
    lua_createtable(l, count + 1, 0);
    for (s32 i = -1; i < count; i++)
    {
        lua_createtable(l, 0, 4);
        lua_pushstring(l, i < 0 ? "this machine" : hosts[i].label);
        lua_setfield(l, -2, "name");
        lua_pushstring(l, i < 0 ? "" : hosts[i].endpoints[0]);
        lua_setfield(l, -2, "address");
        lua_pushboolean(l, i < 0);
        lua_setfield(l, -2, "local");
        lua_pushboolean(l, servers_is_current(i < 0 ? NULL : hosts[i].label));
        lua_setfield(l, -2, "current");
        lua_rawseti(l, -2, i + 2);
    }
    scratch_end(scratch);
    return 1;
}

// rextty.server.current(): {name, address, local}
static s32 lua_api_server_current(lua_State *l)
{
    bool local = address_is_local(&app.rex.address);
    lua_createtable(l, 0, 3);
    lua_pushstring(l, local ? "this machine" : address_name(&app.rex.address));
    lua_setfield(l, -2, "name");
    lua_pushstring(l, app.rex.address.text);
    lua_setfield(l, -2, "address");
    lua_pushboolean(l, local);
    lua_setfield(l, -2, "local");
    return 1;
}

// a target from Lua: a string, or a number (0: the current one; a tab's number)
static const char *lua_api_target(lua_State *l, s32 index, char *buffer, u64 size)
{
    if (lua_type(l, index) == LUA_TNUMBER)
    {
        snprintf(buffer, size, "%lld", (long long)lua_tointeger(l, index));
        return buffer;
    }
    return lua_type(l, index) == LUA_TSTRING ? lua_tostring(l, index) : NULL;
}

// the session opts.session names (a target), "" for every session; a Lua error naming the function if none
static void lua_api_opts_session(lua_State *l, s32 index, const char *function, char *session_id, u64 size)
{
    char number[32];
    session_id[0] = 0;
    if (!lua_istable(l, index))
    {
        if (!lua_isnoneornil(l, index))
        {
            luaL_error(l, "%s: the options are a table", function);
        }
        return;
    }
    lua_getfield(l, index, "session");
    const char *target = lua_api_target(l, -1, number, sizeof number);
    lua_pop(l, 1); // (a string stays in the table)
    if (target && target_session(target, session_id, size))
    {
        char message[256];
        take_error(message, sizeof message);
        luaL_error(l, "%s: %s", function, message);
    }
}

// rextty.client.list({ session = target }): the server's clients (or one session's), each { id, name, version,
// kind, platform, label, user, transport, address, connected_at, lost, current, sessions }
static s32 lua_api_client_list(lua_State *l)
{
    char session_id[96];
    lua_api_opts_session(l, 1, "client.list", session_id, sizeof session_id);
    ArenaTemp scratch = scratch_begin(NULL);
    ClientInfo *clients;
    s32 count = clients_list(scratch.arena, session_id, &clients);
    if (count < 0)
    {
        scratch_end(scratch);
        char message[256];
        take_error(message, sizeof message);
        return luaL_error(l, "client.list: %s", message);
    }
    lua_createtable(l, count, 0);
    for (s32 i = 0; i < count; i++)
    {
        const ClientInfo *c = &clients[i];
        lua_createtable(l, 0, 13);
        const struct
        {
            const char *name, *value;
        } fields[] = {{"id", c->id},
                      {"name", c->name},
                      {"version", c->version},
                      {"kind", c->kind},
                      {"platform", c->platform},
                      {"label", c->label},
                      {"user", c->user},
                      {"transport", c->transport},
                      {"address", c->address},
                      {"connected_at", c->connected_at}};
        for (u64 j = 0; j < array_count(fields); j++)
        {
            lua_pushstring(l, fields[j].value), lua_setfield(l, -2, fields[j].name);
        }
        lua_pushboolean(l, c->lost), lua_setfield(l, -2, "lost");
        lua_pushboolean(l, c->current), lua_setfield(l, -2, "current");
        lua_createtable(l, c->session_count, 0);
        for (s32 j = 0; j < c->session_count; j++)
        {
            lua_pushstring(l, c->session_ids[j]), lua_rawseti(l, -2, j + 1);
        }
        lua_setfield(l, -2, "sessions");
        lua_rawseti(l, -2, i + 1);
    }
    scratch_end(scratch);
    return 1;
}

// rextty.tab.list({ session = target }): every tab of every session (or of one), as { id, name, index, active,
// session }
static s32 lua_api_tab_list(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    char session_id[96];
    lua_api_opts_session(l, 1, "tab.list", session_id, sizeof session_id);
    ArenaTemp scratch = scratch_begin(NULL);
    PaneInfo *items;
    s32 count = target_pane_list(scratch.arena, strcmp(session_id, app.session_id) != 0, &items);
    if (count < 0)
    {
        scratch_end(scratch);
        clear_error();
        return luaL_error(l, "tab.list: can't list the sessions");
    }
    lua_createtable(l, 0, 0);
    s32 n = 0;
    for (s32 i = 0; i < count; i++)
    {
        bool seen = (*session_id && strcmp(items[i].session_id, session_id) != 0);
        for (s32 j = 0; j < i && !seen; j++)
        {
            seen = !strcmp(items[j].tab_id, items[i].tab_id); // (a tab once, for its first pane)
        }
        if (seen)
        {
            continue;
        }
        lua_createtable(l, 0, 5);
        lua_pushstring(l, items[i].tab_id), lua_setfield(l, -2, "id");
        lua_pushstring(l, items[i].tab_name), lua_setfield(l, -2, "name");
        lua_pushinteger(l, items[i].tab_index), lua_setfield(l, -2, "index");
        lua_pushboolean(l, items[i].tab_active), lua_setfield(l, -2, "active");
        lua_pushstring(l, items[i].session_id), lua_setfield(l, -2, "session");
        lua_rawseti(l, -2, ++n);
    }
    scratch_end(scratch);
    return 1;
}

// a pane as Lua sees it: where it is, its names, its program and how it ended; its place on screen only when it is
// shown
static void lua_api_push_pane(lua_State *l, const PaneInfo *info)
{
    Pane *p = pane_by_id(info->block_id);
    const Activity *activity = activity_get(info->block_id);
    lua_createtable(l, 0, 20);
    lua_pushstring(l, info->block_id), lua_setfield(l, -2, "id");
    lua_pushstring(l, target_short_id(info->block_id)), lua_setfield(l, -2, "short_id");
    lua_pushstring(l, info->name), lua_setfield(l, -2, "name");
    lua_pushstring(l, info->session_id), lua_setfield(l, -2, "session");
    lua_pushstring(l, info->tab_id), lua_setfield(l, -2, "tab");
    lua_pushboolean(l, info->floating), lua_setfield(l, -2, "floating");
    char cwd[4096];
    pane_cwd(p, cwd, sizeof cwd);
    lua_pushstring(l, *cwd ? cwd : activity ? activity->cwd : ""), lua_setfield(l, -2, "cwd");
    const char *title = title_own(info->block_id);
    lua_pushstring(l, title), lua_setfield(l, -2, "title");
    const char *program = title_get(info->block_id);
    program = program ? program : activity ? activity->program : "";
    lua_pushstring(l, program), lua_setfield(l, -2, "program");
    char panetype[64]; // (a pane not shown: its program's name, as it would be shown)
    panetype_of(p, panetype, sizeof panetype);
    lua_pushstring(l, p ? panetype : program), lua_setfield(l, -2, "panetype");
    lua_pushstring(l, activity_state_word(info->block_id)), lua_setfield(l, -2, "status");
    lua_pushboolean(l, !strcmp(info->block_id, app.focused)), lua_setfield(l, -2, "focused");
    bool shown = view_block_visible(info->block_id);
    lua_pushboolean(l, shown), lua_setfield(l, -2, "shown");
    bool exited = (p && p->exited) || (activity && activity->exited);
    lua_pushboolean(l, exited), lua_setfield(l, -2, "exited");
    if (exited)
    {
        lua_pushinteger(l, p && p->exited ? p->exit_code : activity->exit_code), lua_setfield(l, -2, "exit_code");
    }
    if (p)
    { // (known from its output: only a pane rextty shows)
        lua_pushboolean(l, p->at_prompt), lua_setfield(l, -2, "at_prompt");
    }
    if (p && shown)
    {
        lua_pushinteger(l, p->x), lua_setfield(l, -2, "x");
        lua_pushinteger(l, p->y), lua_setfield(l, -2, "y");
        lua_pushinteger(l, p->w), lua_setfield(l, -2, "cols");
        lua_pushinteger(l, p->h), lua_setfield(l, -2, "rows");
    }
}

static s32 lua_api_pane_current(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    PaneInfo info;
    if (target_pane(NULL, &info))
    {
        clear_error();
        return lua_pushnil(l), 1;
    }
    lua_api_push_pane(l, &info);
    return 1;
}

// rextty.pane.get(target): the pane a target names, or nil
static s32 lua_api_pane_get(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    char number[32];
    PaneInfo info;
    if (target_pane(lua_api_target(l, 1, number, sizeof number), &info))
    {
        clear_error();
        return lua_pushnil(l), 1;
    }
    lua_api_push_pane(l, &info);
    return 1;
}

// whether a pane is in the tab a target names (its number, id, its end or its name; 0: the one on screen)
static bool lua_api_pane_in_tab(const PaneInfo *info, const char *target)
{
    if (!strcmp(target, "0"))
    {
        return !strcmp(info->tab_id, app.active_tab);
    }
    char number[16];
    snprintf(number, sizeof number, "%d", info->tab_index);
    return !strcmp(target, number) || target_matches(target, info->tab_id, info->tab_name);
}

// rextty.pane.list({ session = target, tab = target }): every pane of every session, or of one session or tab (a
// tab of the session given, else of the one on screen)
static s32 lua_api_pane_list(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    char session_id[96], tab_buffer[32];
    lua_api_opts_session(l, 1, "pane.list", session_id, sizeof session_id);
    const char *tab = NULL;
    if (lua_istable(l, 1))
    {
        lua_getfield(l, 1, "tab");
        tab = lua_api_target(l, -1, tab_buffer, sizeof tab_buffer);
        lua_pop(l, 1); // (a string stays in the table)
    }
    if (tab && !*session_id)
    {
        copy_text(session_id, sizeof session_id, app.session_id); // (a tab's number: of the session on screen)
    }
    ArenaTemp scratch = scratch_begin(NULL);
    PaneInfo *items;
    s32 count = target_pane_list(scratch.arena, strcmp(session_id, app.session_id) != 0, &items);
    if (count < 0)
    {
        scratch_end(scratch);
        clear_error();
        return luaL_error(l, "pane.list: can't list the sessions");
    }
    lua_createtable(l, count, 0);
    s32 n = 0;
    for (s32 i = 0; i < count; i++)
    {
        if ((*session_id && strcmp(items[i].session_id, session_id) != 0) ||
            (tab && !lua_api_pane_in_tab(&items[i], tab)))
        {
            continue;
        }
        lua_api_push_pane(l, &items[i]);
        lua_rawseti(l, -2, ++n);
    }
    scratch_end(scratch);
    return 1;
}

// the pane opts.pane names (a target; none: the focused one), or a Lua error naming the function
static void lua_api_opts_pane(lua_State *l, s32 index, const char *function, PaneInfo *out)
{
    char number[32];
    const char *target = NULL;
    if (lua_istable(l, index))
    {
        lua_getfield(l, index, "pane");
        target = lua_api_target(l, -1, number, sizeof number);
        lua_pop(l, 1); // (a string stays in the table)
    }
    if (target_pane(target, out))
    {
        char message[256];
        take_error(message, sizeof message);
        luaL_error(l, "%s: %s", function, message);
    }
}

static bool lua_api_opts_bool(lua_State *l, s32 index, const char *name)
{
    if (!lua_istable(l, index))
    {
        return false;
    }
    lua_getfield(l, index, name);
    bool value = lua_toboolean(l, -1);
    lua_pop(l, 1);
    return value;
}

// rextty.pane.text(target, { scrollback = true, lines = N }): a pane's lines (as nvim_buf_get_lines), the screen or
// the scrollback too; lines: only the last N of them (the scrollback's too). Blank lines at the end are left out.
static s32 lua_api_pane_text(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    char number[32];
    PaneInfo info;
    if (!lua_isnoneornil(l, 2) && !lua_istable(l, 2))
    {
        return luaL_error(l, "pane.text: the options are a table ({ scrollback = true, lines = N })");
    }
    s64 wanted = -1;
    if (lua_istable(l, 2))
    {
        lua_getfield(l, 2, "lines");
        wanted = lua_isnil(l, -1) ? -1 : MAX(luaL_checkinteger(l, -1), 0);
        lua_pop(l, 1);
    }
    if (target_pane(lua_api_target(l, 1, number, sizeof number), &info))
    {
        char message[256];
        take_error(message, sizeof message);
        return luaL_error(l, "pane.text: %s", message);
    }
    ArenaTemp scratch = scratch_begin(NULL);
    Buffer text = {.arena = scratch.arena};
    if (pane_text(info.session_id, info.block_id, wanted >= 0 || lua_api_opts_bool(l, 2, "scrollback"), &text))
    {
        char message[256];
        take_error(message, sizeof message);
        scratch_end(scratch);
        return luaL_error(l, "pane.text: %s", message);
    }
    const char *start = text.len ? (const char *)text.p : "", *end = start + text.len;
    while (end > start && (end[-1] == '\n' || end[-1] == ' '))
    {
        end--; // (the screen's empty rows under the last line)
    }
    s64 line_count = end > start ? 1 : 0;
    for (const char *c = start; c < end; c++)
    {
        line_count += *c == '\n';
    }
    s64 skip = wanted >= 0 && line_count > wanted ? line_count - wanted : 0;
    lua_createtable(l, (s32)(line_count - skip), 0);
    s32 index = 0;
    for (const char *line = start; line < end && line_count;)
    {
        const char *newline = memchr(line, '\n', (u64)(end - line));
        const char *line_end = newline ? newline : end;
        if (skip > 0)
        {
            skip--;
        }
        else
        {
            lua_pushlstring(l, line, (u64)(line_end - line));
            lua_rawseti(l, -2, ++index);
        }
        line = line_end + 1;
    }
    scratch_end(scratch);
    return 1;
}

// rextty.pane.send(text, { pane = target, keys = true, submit = true })
static s32 lua_api_pane_send(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    u64 n;
    const char *text = luaL_checklstring(l, 1, &n);
    if (!lua_isnoneornil(l, 2) && !lua_istable(l, 2))
    {
        return luaL_error(l, "pane.send: the options are a table ({ pane = ..., keys = true, submit = true })");
    }
    PaneInfo info;
    lua_api_opts_pane(l, 2, "pane.send", &info);
    PaneSendOptions how = {.keys = lua_api_opts_bool(l, 2, "keys"), .submit = lua_api_opts_bool(l, 2, "submit")};
    if (pane_input_send_text(info.session_id, info.block_id, text, n, how))
    {
        char message[256];
        take_error(message, sizeof message);
        return luaL_error(l, "pane.send: %s", message);
    }
    return 0;
}

// rextty.feedkeys(keys): keys as if typed, in Neovim's notation, in the mode rextty is in (nvim_feedkeys)
static s32 lua_api_feedkeys(lua_State *l)
{
    u64 size;
    const char *keys = luaL_checklstring(l, 1, &size);
    clear_error();
    if (key_feed(keys, size))
    {
        char message[256];
        take_error(message, sizeof message);
        return luaL_error(l, "feedkeys: %s", message);
    }
    return 0;
}

static s32 lua_api_notify(lua_State *l)
{
    const char *msg = luaL_checkstring(l, 1);
    const char *level = lua_type(l, 2) == LUA_TSTRING ? lua_tostring(l, 2) : NULL;
    if (lua_isnoneornil(l, 2) || (level && !strcmp(level, "info")))
    {
        notify(false, "%s", msg);
    }
    else if (level && !strcmp(level, "warn"))
    {
        notify_warning("%s", msg);
    }
    else if (level && !strcmp(level, "error"))
    {
        notify(true, "%s", msg);
    }
    else if (level)
    {
        return luaL_error(l, "notify: the level is \"info\", \"warn\" or \"error\", not \"%s\"", level);
    }
    else
    {
        return luaL_error(l, "notify: the level is \"info\", \"warn\" or \"error\", not a %s", luaL_typename(l, 2));
    }
    return 0;
}

static s32 lua_api_print(lua_State *l)
{ // print() goes to the bar, not over the screen (the text is built on Lua's stack: a __tostring that raises
  // leaves nothing behind)
    s32 n = lua_gettop(l);
    lua_getglobal(l, "tostring");
    s32 tostring = lua_gettop(l), parts = 0;
    for (s32 i = 1; i <= n; i++)
    {
        if (i > 1)
        {
            lua_pushliteral(l, " ");
            parts++;
        }
        lua_pushvalue(l, tostring);
        lua_pushvalue(l, i);
        lua_call(l, 1, 1);
        if (!lua_isstring(l, -1))
        {
            lua_pop(l, 1);
            lua_pushliteral(l, "");
        }
        parts++;
    }
    lua_concat(l, parts);
    notify(false, "%s", lua_tostring(l, -1));
    return 0;
}

// rextty.autocmd.set(event, fn, opts): fn(event) runs on the event; returns the id for del
static s32 lua_api_autocmd_set(lua_State *l)
{
    const char *event = luaL_checkstring(l, 1);
    luaL_checktype(l, 2, LUA_TFUNCTION);
    bool known = false;
    for (u64 i = 0; i < array_count(autocmd_events); i++)
    {
        known = known || !strcmp(autocmd_events[i], event);
    }
    if (!known)
    {
        return luaL_error(
            l, "autocmd: no event '%s' (attached, session_changed, tab_changed, pane_changed, panetype, theme_changed)",
            event);
    }
    lua_getfield(l, LUA_REGISTRYINDEX, AUTOCMDS);
    lua_createtable(l, 0, 3);
    lua_pushstring(l, event), lua_setfield(l, -2, "event");
    lua_pushvalue(l, 2), lua_setfield(l, -2, "fn");
    if (lua_istable(l, 3))
    {
        lua_getfield(l, 3, "desc"), lua_setfield(l, -2, "desc");
    }
    lua_rawseti(l, -2, ++config_autocmd_last_id);
    lua_pop(l, 1);
    lua_pushinteger(l, config_autocmd_last_id);
    return 1;
}

static s32 lua_api_autocmd_del(lua_State *l)
{
    s32 id = (s32)luaL_checkinteger(l, 1);
    lua_getfield(l, LUA_REGISTRYINDEX, AUTOCMDS);
    lua_pushnil(l);
    lua_rawseti(l, -2, id);
    lua_pop(l, 1);
    return 0;
}

// rextty.autocmd.list(): every autocmd, as {id, event, desc, fn}
static s32 lua_api_autocmd_list(lua_State *l)
{
    lua_newtable(l);
    lua_getfield(l, LUA_REGISTRYINDEX, AUTOCMDS);
    s32 k = 1;
    for (s32 id = 1; id <= config_autocmd_last_id; id++)
    {
        lua_rawgeti(l, -1, id);
        if (!lua_istable(l, -1))
        {
            lua_pop(l, 1);
            continue;
        }
        lua_pushinteger(l, id), lua_setfield(l, -2, "id");
        lua_rawseti(l, -3, k++);
    }
    lua_pop(l, 1);
    return 1;
}

// --- theme ------------------------------------------------------------------
// A theme is a table of colours ("#rrggbb"): foreground and background, and if it likes cursor, cursor_text,
// selection_background, selection_foreground and palette (palette[0] to palette[255]: { [0] = "#..", "#..", ... }).

static const char *const lua_api_theme_keys[] = {
    "foreground", "background", "cursor", "selection_background", "cursor_text", "selection_foreground", "palette"};

static bool lua_api_theme_color(lua_State *l, s32 index, const char *name, const char *key, GhosttyColorRgb *color)
{
    const char *text = lua_tostring(l, index);
    if (!theme_parse_rgb(text, color))
    {
        fail("theme: %s: %s: \"#rrggbb\", not '%s'", name, key, text ? text : luaL_typename(l, index));
        return false;
    }
    return true;
}

// the theme in the table at index; -1 if it's wrong (fail)
static s32 lua_api_theme_read(lua_State *l, s32 table, const char *name, Theme *theme)
{
    *theme = (Theme){0};
    theme_default_palette(theme->palette);
    bool has[array_count(lua_api_theme_keys)] = {0};
    GhosttyColorRgb *colors[] = {&theme->foreground,           &theme->background,  &theme->cursor,
                                 &theme->selection_background, &theme->cursor_text, &theme->selection_foreground};
    lua_pushnil(l);
    while (lua_next(l, table))
    {
        const char *key = lua_type(l, -2) == LUA_TSTRING ? lua_tostring(l, -2) : "";
        u64 k = 0;
        while (k < array_count(lua_api_theme_keys) && strcmp(lua_api_theme_keys[k], key))
        {
            k++;
        }
        bool ok = true;
        if (k == array_count(lua_api_theme_keys))
        {
            fail("theme: %s: no colour '%s' (foreground, background, cursor, cursor_text, selection_background, "
                 "selection_foreground, palette)",
                 name, key[0] ? key : luaL_typename(l, -2));
            ok = false;
        }
        else if (k < array_count(colors))
        {
            ok = lua_api_theme_color(l, -1, name, key, colors[k]);
        }
        else if (!lua_istable(l, -1))
        {
            fail("theme: %s: palette: a table, { [0] = \"#rrggbb\", ... }", name);
            ok = false;
        }
        else
        {
            s32 palette = lua_gettop(l);
            lua_pushnil(l);
            while (ok && lua_next(l, palette))
            {
                lua_Number index = lua_type(l, -2) == LUA_TNUMBER ? lua_tonumber(l, -2) : -1;
                if (index < 0 || index > 255 || index != floor(index))
                {
                    fail("theme: %s: palette: the colours' numbers are 0 to 255", name);
                    ok = false;
                }
                if (ok)
                { // (cast only once it's in range)
                    char what[32];
                    snprintf(what, sizeof what, "palette[%d]", (s32)index);
                    ok = lua_api_theme_color(l, -1, name, what, &theme->palette[(s32)index]);
                }
                lua_pop(l, 1);
            }
            if (!ok)
            {
                lua_pop(l, 1); // (lua_next stopped early: its key)
            }
        }
        if (!ok)
        {
            lua_pop(l, 2);
            return -1;
        }
        has[k] = true;
        lua_pop(l, 1);
    }
    if (!has[0] || !has[1])
    {
        fail("theme: %s: it needs a foreground and a background", name);
        return -1;
    }
    theme->cursor = has[2] ? theme->cursor : theme->foreground;
    theme->selection_background =
        has[3] ? theme->selection_background : theme_mix(theme->background, theme->foreground, 0.25);
    theme->has_cursor_text = has[4];
    theme->has_selection_foreground = has[5];
    return 0;
}

// <config>/themes/NAME.lua, if it's there (a name with a / or starting with . isn't looked for)
static bool lua_api_theme_file(const char *name, char *path, u64 size)
{
    if (app_clean || !name[0] || name[0] == '.' || strchr(name, '/'))
    {
        return false;
    }
    s32 length = snprintf(path, size, "%s/themes/%s.lua", config_dir, name);
    return length > 0 && (u64)length < size && access(path, R_OK) == 0;
}

static s32 lua_api_theme_get(const char *name, Theme *theme)
{
    lua_State *l = config_lua;
    if (!l)
    {
        return 0;
    }
    s32 top = lua_gettop(l), result = 0;
    char path[1200];
    lua_getfield(l, LUA_REGISTRYINDEX, THEMES);
    lua_getfield(l, -1, name);
    if (lua_istable(l, -1))
    {
        result = lua_api_theme_read(l, lua_gettop(l), name, theme) ? -1 : 1;
    }
    else if (lua_api_theme_file(name, path, sizeof path))
    {
        bool failed = luaL_loadfile(l, path) != 0;
        if (!failed)
        { // (counted as running: a theme file that reloads the config can't close the state under itself)
            config_running++;
            failed = lua_pcall(l, 0, 1, 0) != 0;
            config_running--;
        }
        if (failed)
        {
            fail("theme: %s: %s", name, lua_tostring(l, -1));
            result = -1;
        }
        else if (!lua_istable(l, -1))
        {
            fail("theme: %s: %s returns no table of colours", name, path);
            result = -1;
        }
        else
        {
            result = lua_api_theme_read(l, lua_gettop(l), name, theme) ? -1 : 1;
        }
    }
    lua_settop(l, top);
    return result;
}

static void lua_api_theme_names(Arena *arena, char ***names, s32 *count, s32 *capacity)
{
    lua_State *l = config_lua;
    if (!l)
    {
        return;
    }
    lua_getfield(l, LUA_REGISTRYINDEX, THEMES);
    lua_pushnil(l);
    while (lua_next(l, -2))
    {
        if (lua_type(l, -2) == LUA_TSTRING)
        {
            *arena_array_push(arena, *names, *count, *capacity) = arena_copy_text(arena, lua_tostring(l, -2));
        }
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/themes", config_dir);
    DIR *d = app_clean ? NULL : opendir(dir);
    for (struct dirent *e = d ? readdir(d) : NULL; e; e = readdir(d))
    {
        u64 length = strlen(e->d_name);
        if (length > 4 && e->d_name[0] != '.' && !strcmp(e->d_name + length - 4, ".lua"))
        {
            *arena_array_push(arena, *names, *count, *capacity) = arena_push_text(arena, e->d_name, length - 4);
        }
    }
    if (d)
    {
        closedir(d);
    }
}

// rextty.theme.set(name, colours): a theme init.lua (or :lua) gives, found before a file or a built-in one
static s32 lua_api_theme_set(lua_State *l)
{
    const char *name = luaL_checkstring(l, 1);
    luaL_checktype(l, 2, LUA_TTABLE);
    Theme theme;
    if (!name[0] || lua_api_theme_read(l, 2, name, &theme))
    {
        if (!name[0])
        {
            fail("theme.set: a name");
        }
        char message[512];
        take_error(message, sizeof message);
        return luaL_error(l, "%s", message);
    }
    lua_getfield(l, LUA_REGISTRYINDEX, THEMES);
    lua_pushvalue(l, 2);
    lua_setfield(l, -2, name);
    lua_pop(l, 1);
    return 0;
}

static s32 lua_api_theme_del(lua_State *l)
{
    const char *name = luaL_checkstring(l, 1);
    lua_getfield(l, LUA_REGISTRYINDEX, THEMES);
    lua_pushnil(l);
    lua_setfield(l, -2, name);
    lua_pop(l, 1);
    return 0;
}

// rextty.theme.list(): every theme's name (init.lua's, the files in <config>/themes, the built-in ones), sorted
static s32 lua_api_theme_list(lua_State *l)
{
    ArenaTemp scratch = scratch_begin(NULL);
    char **names;
    s32 count = theme_names(scratch.arena, &names);
    lua_createtable(l, count, 0);
    for (s32 i = 0; i < count; i++)
    {
        lua_pushstring(l, names[i]);
        lua_rawseti(l, -2, i + 1);
    }
    scratch_end(scratch);
    return 1;
}

// rextty.theme.get(name): a theme's colours, as rextty.theme.set takes them (to start one of your own from it)
static s32 lua_api_theme_get_table(lua_State *l)
{
    const char *name = luaL_checkstring(l, 1);
    Theme theme;
    s32 found = theme_find(name, &theme);
    if (found <= 0)
    {
        if (found == 0)
        {
            fail("theme: %s: no theme of that name (:themes lists them)", name);
        }
        char message[512];
        take_error(message, sizeof message);
        return luaL_error(l, "%s", message);
    }
    char text[16];
    lua_createtable(l, 0, 7);
    const GhosttyColorRgb *colors[] = {&theme.foreground,           &theme.background,  &theme.cursor,
                                       &theme.selection_background, &theme.cursor_text, &theme.selection_foreground};
    bool has[] = {true, true, true, true, theme.has_cursor_text, theme.has_selection_foreground};
    for (u64 i = 0; i < array_count(colors); i++)
    {
        if (has[i])
        {
            snprintf(text, sizeof text, "#%02x%02x%02x", colors[i]->r, colors[i]->g, colors[i]->b);
            lua_pushstring(l, text);
            lua_setfield(l, -2, lua_api_theme_keys[i]);
        }
    }
    lua_createtable(l, 255, 1);
    for (s32 i = 0; i < 256; i++)
    {
        snprintf(text, sizeof text, "#%02x%02x%02x", theme.palette[i].r, theme.palette[i].g, theme.palette[i].b);
        lua_pushstring(l, text);
        lua_rawseti(l, -2, i);
    }
    lua_setfield(l, -2, "palette");
    return 1;
}

// --- color ------------------------------------------------------------------
// The colours of what is shown, as Neovim's highlight groups: the theme's (by name, the palette's by number) and
// rextty's own. rextty.color.set changes one until the next theme; in a theme_changed autocmd, for every theme.

// the colour named at index 1: a name, or a palette number (*palette_index; else -1)
static const char *lua_api_color_name(lua_State *l, s32 *palette_index)
{
    *palette_index = -1;
    if (lua_type(l, 1) == LUA_TNUMBER)
    {
        lua_Number number = lua_tonumber(l, 1);
        *palette_index = number >= 0 && number <= 255 && number == floor(number) ? (s32)number : 256;
        return "";
    }
    return luaL_checkstring(l, 1);
}

// rextty.color.set(name, "#rrggbb"): one colour of what is shown (a number: that palette colour)
static s32 lua_api_color_set(lua_State *l)
{
    s32 palette_index;
    const char *name = lua_api_color_name(l, &palette_index);
    clear_error();
    if (theme_color_set(name, palette_index, lua_tostring(l, 2)))
    {
        char message[512];
        take_error(message, sizeof message);
        return luaL_error(l, "%s", message);
    }
    return 0;
}

// rextty.color.get(name): the colour, or nil if there's none of that name (or it isn't set)
static s32 lua_api_color_get(lua_State *l)
{
    s32 palette_index;
    const char *name = lua_api_color_name(l, &palette_index);
    char text[16];
    if (theme_color_get(name, palette_index, text, sizeof text))
    {
        lua_pushstring(l, text);
    }
    else
    {
        lua_pushnil(l);
    }
    return 1;
}

// rextty.color.list(): every colour shown, by name, and the palette (a theme's, when one is shown)
static s32 lua_api_color_list(lua_State *l)
{
    char text[16];
    lua_newtable(l);
    for (s32 i = 0; theme_color_name(i); i++)
    {
        if (theme_color_get(theme_color_name(i), -1, text, sizeof text))
        {
            lua_pushstring(l, text);
            lua_setfield(l, -2, theme_color_name(i));
        }
    }
    if (theme_color_get("", 0, text, sizeof text))
    {
        lua_createtable(l, 255, 1);
        for (s32 i = 0; i < 256; i++)
        {
            theme_color_get("", i, text, sizeof text);
            lua_pushstring(l, text);
            lua_rawseti(l, -2, i);
        }
        lua_setfield(l, -2, "palette");
    }
    return 1;
}

// --- ui.select / ui.input -----------------------------------------------------

// what a select or an input keeps of the Lua that opened it (a :reload can close the minibuffer, and the callback that
// runs then can open another, with refs into the state that goes: the generation says so)
typedef struct
{
    s32 items_ref, fn_ref;
    u64 generation;
} LuaPick;

static void lua_api_on_select_done(void *context, s32 idx, const char *query)
{
    LuaPick *r = context;
    if (config_lua && r->generation == config_generation)
    {
        lua_rawgeti(config_lua, LUA_REGISTRYINDEX, r->fn_ref);
        if (idx >= 0)
        {
            lua_rawgeti(config_lua, LUA_REGISTRYINDEX, r->items_ref);
            lua_rawgeti(config_lua, -1, idx + 1);
            lua_remove(config_lua, -2);
            lua_pushinteger(config_lua, idx + 1);
        }
        else
        {
            lua_pushnil(config_lua);
            lua_pushnil(config_lua);
        }
        lua_pushstring(config_lua, query ? query : "");
        config_pcall(3, 0);
        config_unref(r->items_ref);
        config_unref(r->fn_ref);
    }
}

// rextty.ui.select(items, opts, on_choice): on_choice(item, index, query)
static s32 lua_api_ui_select(lua_State *l)
{
    luaL_checktype(l, 1, LUA_TTABLE);
    luaL_checktype(l, 3, LUA_TFUNCTION);
    const char *prompt = NULL;
    s32 fmt = 0;
    if (lua_istable(l, 2))
    {
        prompt = lua_api_string_field(l, 2, "prompt");
        lua_getfield(l, 2, "format_item");
        if (lua_isfunction(l, -1))
        {
            fmt = lua_gettop(l);
        }
        else
        {
            lua_pop(l, 1);
        }
    }
    s32 n = (s32)lua_objlen(l, 1);
    // labels (kept on the Lua stack until the minibuffer has them)
    const char **labels = lua_newuserdata(l, sizeof *labels * (u64)MAX(n, 1));
    s32 base = lua_gettop(l);
    for (s32 i = 1; i <= n; i++)
    {
        if (fmt)
        {
            lua_pushvalue(l, fmt);
            lua_rawgeti(l, 1, i);
            lua_call(l, 1, 1);
        }
        else
        {
            lua_getglobal(l, "tostring");
            lua_rawgeti(l, 1, i);
            lua_call(l, 1, 1);
        }
        if (!lua_isstring(l, -1))
        {
            lua_pop(l, 1);
            lua_pushstring(l, "?");
        }
        labels[i - 1] = lua_tostring(l, -1);
    }
    LuaPick r = {.generation = config_generation};
    lua_pushvalue(l, 1);
    r.items_ref = luaL_ref(l, LUA_REGISTRYINDEX);
    lua_pushvalue(l, 3);
    r.fn_ref = luaL_ref(l, LUA_REGISTRYINDEX);
    s32 ok = ui_select(labels, n, prompt ? prompt : "> ", lua_api_on_select_done, &r, sizeof r);
    lua_settop(l, base - 1);
    if (ok)
    { // (didn't start: notified)
        config_unref(r.items_ref);
        config_unref(r.fn_ref);
    }
    return 0;
}

// (the prompt always ends here, cancelled too: the function is let go of here)
static void lua_api_on_input_done(void *context, const char *text)
{
    LuaPick *r = context;
    if (!config_lua || r->generation != config_generation)
    {
        return;
    }
    lua_rawgeti(config_lua, LUA_REGISTRYINDEX, r->fn_ref);
    if (text)
    {
        lua_pushstring(config_lua, text);
    }
    else
    {
        lua_pushnil(config_lua);
    }
    config_pcall(1, 0);
    config_unref(r->fn_ref);
}

// rextty.ui.input(opts, on_confirm): on_confirm(text) (nil if cancelled)
static s32 lua_api_ui_input(lua_State *l)
{
    const char *prompt = "", *def = NULL;
    if (lua_istable(l, 1))
    {
        lua_getfield(l, 1, "prompt");
        prompt = lua_isstring(l, -1) ? lua_tostring(l, -1) : "";
        lua_getfield(l, 1, "default");
        def = lua_tostring(l, -1);
    }
    luaL_checktype(l, 2, LUA_TFUNCTION);
    lua_pushvalue(l, 2);
    LuaPick pick = {.fn_ref = luaL_ref(l, LUA_REGISTRYINDEX), .generation = config_generation};
    prompt_open(prompt, def, false, lua_api_on_input_done, &pick, sizeof pick);
    return 0;
}

// ---------------------------------------------------------------------------
// the module

// rextty.cmd("tabnew x") runs a command line; rextty.cmd.tabnew("x") the same (as vim.cmd)
static const char config_prelude[] = "local run = rextty.cmd\n"
                                     "rextty.cmd = setmetatable({}, {\n"
                                     "  __call = function(_, line) return run(line) end,\n"
                                     "  __index = function(_, name) return function(...)\n"
                                     "    local line = name\n"
                                     "    for i = 1, select('#', ...) do\n"
                                     "      local word = select(i, ...)\n"
                                     "      if word ~= nil then line = line .. ' ' .. tostring(word) end\n"
                                     "    end\n"
                                     "    return run(line)\n"
                                     "  end end,\n"
                                     "})\n";

static void lua_api_set_functions(const luaL_Reg *fns)
{
    for (; fns->name; fns++)
    {
        lua_pushcfunction(config_lua, fns->func);
        lua_setfield(config_lua, -2, fns->name);
    }
}

// ---------------------------------------------------------------------------
// timers and programs (async.c)

// rextty.timer.set(ms, fn, { every = ms }): fn after ms, and again every `every` ms; its id (for timer.del)
static s32 lua_api_timer_set(lua_State *l)
{
    lua_Number ms = luaL_checknumber(l, 1);
    luaL_checktype(l, 2, LUA_TFUNCTION);
    lua_Number every = 0;
    if (lua_istable(l, 3))
    {
        lua_getfield(l, 3, "every");
        every = lua_isnil(l, -1) ? 0 : luaL_checknumber(l, -1);
        lua_pop(l, 1);
    }
    else if (!lua_isnoneornil(l, 3))
    {
        return luaL_error(l, "timer.set: the options are a table ({ every = ms })");
    }
    if (!(ms >= 0) || !(every >= 0)) // (NaN too: it would fire on every tick)
    {
        return luaL_error(l, "timer.set: a time is 0 ms or more");
    }
    lua_pushvalue(l, 2);
    s32 ref = luaL_ref(l, LUA_REGISTRYINDEX);
    lua_pushinteger(l, async_timer_set(ms, every, ref));
    return 1;
}

static s32 lua_api_timer_del(lua_State *l)
{
    async_timer_del((s32)luaL_checkinteger(l, 1));
    return 0;
}

// rextty.timer.list(): { id, ms (till it runs), every }
static s32 lua_api_timer_list(lua_State *l)
{
    s32 count;
    const AsyncTimer *timers = async_timers(&count);
    f64 now = time_now_ms();
    lua_createtable(l, count, 0);
    for (s32 i = 0; i < count; i++)
    {
        lua_createtable(l, 0, 3);
        lua_pushinteger(l, timers[i].id), lua_setfield(l, -2, "id");
        lua_pushnumber(l, MAX(timers[i].at - now, 0)), lua_setfield(l, -2, "ms");
        lua_pushnumber(l, timers[i].every_ms), lua_setfield(l, -2, "every");
        lua_rawseti(l, -2, i + 1);
    }
    return 1;
}

// the pane opts.pane names, as lua_api_opts_pane, and its terminal here; a Lua error naming the function if it isn't
static Pane *lua_api_opts_pane_here(lua_State *l, s32 index, const char *function)
{
    PaneInfo info;
    lua_api_opts_pane(l, index, function, &info);
    Pane *p = pane_by_id(info.block_id);
    if (!p || !p->term)
    {
        luaL_error(l, "%s: the pane isn't in the session shown", function);
    }
    return p;
}

// a mark's name: one character
static u32 lua_api_mark_name(lua_State *l, const char *function)
{
    u64 size = 0;
    const char *name = luaL_checklstring(l, 1, &size);
    if (size != 1)
    {
        luaL_error(l, "%s: a mark is one character (a-z, A-Z)", function);
    }
    return (u8)name[0];
}

// rextty.mark.set(name, { pane, line, col }): as m in NORMAL mode, at line (1: the top of the pane's text) and col (0:
// the first); without a line, at NORMAL mode's cursor
static s32 lua_api_mark_set(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    u32 name = lua_api_mark_name(l, "mark.set");
    Pane *p = lua_api_opts_pane_here(l, 2, "mark.set");
    Pane *normal_pane_now;
    Point at = {0, -1};
    if (lua_istable(l, 2))
    {
        lua_getfield(l, 2, "line");
        if (!lua_isnil(l, -1))
        {
            at.y = (s32)luaL_checkinteger(l, -1) - 1;
        }
        lua_getfield(l, 2, "col");
        at.x = lua_isnil(l, -1) ? 0 : (s32)luaL_checkinteger(l, -1);
        lua_pop(l, 2);
    }
    if (at.y < 0 && !(normal_where(&normal_pane_now, &at) && normal_pane_now == p))
    {
        return luaL_error(l, "mark.set: a line, or NORMAL mode on the pane");
    }
    if (mark_set_at(name, p, at))
    {
        char err[512];
        take_error(err, sizeof err);
        return luaL_error(l, "%s", err);
    }
    return 0;
}

// rextty.mark.del(name, { pane }): true if it was set
static s32 lua_api_mark_del(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    u32 name = lua_api_mark_name(l, "mark.del");
    bool global = name >= 'A' && name <= 'Z'; // (any pane's)
    Pane *p = global ? NULL : lua_api_opts_pane_here(l, 2, "mark.del");
    lua_pushboolean(l, mark_delete(name, p ? p->block_id : ""));
    return 1;
}

// a mark or a jump as Lua sees it: { name, session, pane, line, col, text } (line nil when its pane isn't here)
static void lua_api_push_mark(lua_State *l, const MarkInfo *info)
{
    lua_createtable(l, 0, 6);
    if (info->name)
    {
        char name[2] = {info->name, 0};
        lua_pushstring(l, name), lua_setfield(l, -2, "name");
    }
    lua_pushstring(l, info->session_id), lua_setfield(l, -2, "session");
    lua_pushstring(l, info->block_id), lua_setfield(l, -2, "pane");
    if (info->line)
    {
        lua_pushinteger(l, info->line), lua_setfield(l, -2, "line");
    }
    lua_pushinteger(l, info->x), lua_setfield(l, -2, "col");
    lua_pushstring(l, info->text), lua_setfield(l, -2, "text");
}

// rextty.mark.list({ pane }): the marks of every pane and the global ones, or of one pane (a target) and the global
static s32 lua_api_mark_list(lua_State *l)
{
    clear_error(); // (a call from Lua starts clean: only the first error is kept)
    bool one_pane = false;
    if (lua_istable(l, 1))
    {
        lua_getfield(l, 1, "pane");
        one_pane = !lua_isnil(l, -1);
        lua_pop(l, 1);
    }
    Pane *p = one_pane ? lua_api_opts_pane_here(l, 1, "mark.list") : NULL;
    ArenaTemp scratch = scratch_begin(NULL);
    MarkInfo *items;
    s32 count = mark_list(scratch.arena, p ? p->block_id : NULL, &items);
    lua_createtable(l, count, 0);
    for (s32 i = 0; i < count; i++)
    {
        lua_api_push_mark(l, &items[i]);
        lua_rawseti(l, -2, i + 1);
    }
    scratch_end(scratch);
    return 1;
}

// rextty.jump.list(): the jump list, oldest first, and the index of the place shown (as Neovim's getjumplist())
static s32 lua_api_jump_list(lua_State *l)
{
    ArenaTemp scratch = scratch_begin(NULL);
    MarkInfo *items;
    s32 current;
    s32 count = jump_list(scratch.arena, &items, &current);
    lua_createtable(l, count, 0);
    for (s32 i = 0; i < count; i++)
    {
        lua_api_push_mark(l, &items[i]);
        lua_rawseti(l, -2, i + 1);
    }
    lua_pushinteger(l, current + 1);
    scratch_end(scratch);
    return 2;
}

// a signal by its number or name ("TERM", "KILL", "INT", "HUP"); -1 if it is neither
static s32 lua_api_signal(lua_State *l, s32 index)
{
    if (lua_isnoneornil(l, index))
    {
        return SIGTERM;
    }
    if (lua_type(l, index) == LUA_TNUMBER)
    {
        return (s32)lua_tointeger(l, index);
    }
    static const struct
    {
        const char *name;
        s32 number;
    } names[] = {{"TERM", SIGTERM}, {"KILL", SIGKILL}, {"INT", SIGINT}, {"HUP", SIGHUP}};
    const char *name = lua_tostring(l, index);
    for (u64 i = 0; name && i < array_count(names); i++)
    {
        if (!strcasecmp(name, names[i].name) || (!strncasecmp(name, "SIG", 3) && !strcasecmp(name + 3, names[i].name)))
        {
            return names[i].number;
        }
    }
    return -1;
}

// the object's kill(signal), as vim.system's: obj:kill() (TERM), obj:kill("KILL") or a number
static s32 lua_api_system_kill(lua_State *l)
{
    luaL_checktype(l, 1, LUA_TTABLE);
    lua_getfield(l, 1, "id");
    s32 id = (s32)lua_tointeger(l, -1);
    lua_pop(l, 1);
    s32 signal_number = lua_api_signal(l, 2);
    if (signal_number < 0)
    {
        return luaL_error(l, "kill: a signal is a number, or TERM, KILL, INT or HUP");
    }
    lua_pushboolean(l, async_kill(id, signal_number));
    return 1;
}

// rextty.system(argv, { cwd, stdin, timeout_ms }, on_exit), as Neovim's vim.system: runs argv (no shell) without
// waiting for it; on_exit({ code, signal, stdout, stderr }) once it ended. Returns { id, kill = fn }.
static s32 lua_api_system(lua_State *l)
{
    luaL_checktype(l, 1, LUA_TTABLE);
    s32 argc = (s32)lua_objlen(l, 1);
    if (argc < 1 || argc > 256)
    {
        return luaL_error(l, "system: the program and its arguments, as a list ({ \"make\", \"test\" })");
    }
    clear_error();
    luaL_checkstack(l, argc + 8, "system: too many arguments");
    const char *argv[257];
    for (s32 i = 0; i < argc; i++)
    { // (each stays on the stack until the program has started: a number's text is a new string, held only there)
        lua_rawgeti(l, 1, i + 1);
        argv[i] = lua_type(l, -1) == LUA_TSTRING || lua_type(l, -1) == LUA_TNUMBER ? lua_tostring(l, -1) : NULL;
        if (!argv[i])
        {
            return luaL_error(l, "system: argument %d isn't a string", i + 1);
        }
    }
    argv[argc] = NULL;
    const char *cwd = NULL, *stdin_text = NULL;
    u64 stdin_size = 0;
    lua_Number timeout_ms = 0;
    s32 on_exit = 3;
    if (lua_isfunction(l, 2))
    {
        on_exit = 2; // (no options: the function second, as vim.system takes it)
    }
    else if (lua_istable(l, 2))
    {
        lua_getfield(l, 2, "cwd"); // (these stay on the stack too)
        cwd = lua_tostring(l, -1);
        lua_getfield(l, 2, "stdin");
        stdin_text = lua_tolstring(l, -1, &stdin_size);
        lua_getfield(l, 2, "timeout_ms");
        timeout_ms = lua_isnil(l, -1) ? 0 : luaL_checknumber(l, -1);
        if (!(timeout_ms >= 0))
        {
            return luaL_error(l, "system: timeout_ms is 0 or more");
        }
    }
    else if (!lua_isnoneornil(l, 2))
    {
        return luaL_error(l, "system: the options are a table ({ cwd = ..., stdin = ..., timeout_ms = ... })");
    }
    s32 ref = 0;
    if (lua_isfunction(l, on_exit))
    {
        lua_pushvalue(l, on_exit);
        ref = luaL_ref(l, LUA_REGISTRYINDEX);
    }
    else if (!lua_isnoneornil(l, on_exit))
    {
        return luaL_error(l, "system: on_exit is a function");
    }
    s32 id = async_system(argv, cwd, stdin_text, stdin_size, timeout_ms, ref);
    if (id < 0)
    {
        config_unref(ref);
        char message[256];
        take_error(message, sizeof message);
        return luaL_error(l, "system: %s", message);
    }
    lua_createtable(l, 0, 2);
    lua_pushinteger(l, id), lua_setfield(l, -2, "id");
    lua_pushcfunction(l, lua_api_system_kill), lua_setfield(l, -2, "kill");
    return 1;
}

static void lua_api_subtable(const char *name, const luaL_Reg *fns)
{
    lua_newtable(config_lua);
    lua_api_set_functions(fns);
    lua_setfield(config_lua, -2, name);
}

// the rextty module, a global in the new state (config_setup)
static void lua_api_open(void)
{
    lua_newtable(config_lua); // rextty
    static const luaL_Reg top[] = {{"cmd", lua_api_cmd},
                                   {"feedkeys", lua_api_feedkeys},
                                   {"notify", lua_api_notify},
                                   {"system", lua_api_system},
                                   {NULL, NULL}};
    lua_api_set_functions(top);
    static const luaL_Reg keymap[] = {{"set", lua_api_keymap_set},
                                      {"del", lua_api_keymap_del},
                                      {"list", lua_api_keymap_list},
                                      {"group", lua_api_keymap_group},
                                      {NULL, NULL}};
    lua_api_subtable("keymap", keymap);
    static const luaL_Reg command[] = {
        {"set", lua_api_command_set}, {"del", lua_api_command_del}, {"list", lua_api_command_list}, {NULL, NULL}};
    lua_api_subtable("command", command);
    static const luaL_Reg autocmd[] = {
        {"set", lua_api_autocmd_set}, {"del", lua_api_autocmd_del}, {"list", lua_api_autocmd_list}, {NULL, NULL}};
    lua_api_subtable("autocmd", autocmd);
    static const luaL_Reg timer[] = {
        {"set", lua_api_timer_set}, {"del", lua_api_timer_del}, {"list", lua_api_timer_list}, {NULL, NULL}};
    lua_api_subtable("timer", timer);
    static const luaL_Reg action[] = {{"run", lua_api_action_run}, {"list", lua_api_action_list}, {NULL, NULL}};
    lua_api_subtable("action", action);
    static const luaL_Reg session[] = {
        {"list", lua_api_session_list}, {"current", lua_api_session_current}, {NULL, NULL}};
    lua_api_subtable("session", session);
    static const luaL_Reg server[] = {{"list", lua_api_server_list}, {"current", lua_api_server_current}, {NULL, NULL}};
    lua_api_subtable("server", server);
    static const luaL_Reg client[] = {{"list", lua_api_client_list}, {NULL, NULL}};
    lua_api_subtable("client", client);
    static const luaL_Reg tab[] = {{"list", lua_api_tab_list}, {NULL, NULL}};
    lua_api_subtable("tab", tab);
    static const luaL_Reg pane[] = {{"current", lua_api_pane_current}, {"get", lua_api_pane_get},
                                    {"list", lua_api_pane_list},       {"send", lua_api_pane_send},
                                    {"text", lua_api_pane_text},       {NULL, NULL}};
    lua_api_subtable("pane", pane);
    static const luaL_Reg ui[] = {{"select", lua_api_ui_select}, {"input", lua_api_ui_input}, {NULL, NULL}};
    lua_api_subtable("ui", ui);
    static const luaL_Reg theme[] = {{"set", lua_api_theme_set},
                                     {"del", lua_api_theme_del},
                                     {"list", lua_api_theme_list},
                                     {"get", lua_api_theme_get_table},
                                     {NULL, NULL}};
    lua_api_subtable("theme", theme);
    static const luaL_Reg color[] = {
        {"set", lua_api_color_set}, {"get", lua_api_color_get}, {"list", lua_api_color_list}, {NULL, NULL}};
    lua_api_subtable("color", color);
    static const luaL_Reg mark[] = {
        {"set", lua_api_mark_set}, {"del", lua_api_mark_del}, {"list", lua_api_mark_list}, {NULL, NULL}};
    lua_api_subtable("mark", mark);
    static const luaL_Reg jump[] = {{"list", lua_api_jump_list}, {NULL, NULL}};
    lua_api_subtable("jump", jump);
    lua_newtable(config_lua); // opt: a proxy
    lua_newtable(config_lua);
    lua_pushcfunction(config_lua, options_get);
    lua_setfield(config_lua, -2, "__index");
    lua_pushcfunction(config_lua, options_set);
    lua_setfield(config_lua, -2, "__newindex");
    lua_setmetatable(config_lua, -2);
    lua_setfield(config_lua, -2, "opt");
    lua_pushstring(config_lua, config_dir);
    lua_setfield(config_lua, -2, "config_dir");
    lua_pushstring(config_lua, "0.2.0");
    lua_setfield(config_lua, -2, "version");
    lua_setglobal(config_lua, "rextty");
    if (luaL_loadbuffer(config_lua, config_prelude, sizeof config_prelude - 1, "=prelude") ||
        lua_pcall(config_lua, 0, 0, 0))
    {
        LOG("lua prelude: %s", lua_tostring(config_lua, -1));
        lua_pop(config_lua, 1);
    }
}
