// The user's mappings, as Neovim's: what is typed (lhs), in which mode, and the keys typed in its place (rhs) or the
// Lua function that runs. They are rextty's alone: Rex resolves the other keys (keymap.c), which looks here first, and
// hears nothing of these. So a server can't send one, and Rex doesn't warn of a mapping that begins as another.

static struct
{
    Arena *arena; // (until the config is read again, or mapping_compact)
    Mapping *items;
    s32 count, capacity;
    s32 removed_count; // those whose text is still in the arena
    s32 typed_count;   // the count typed before the mapping that runs
} mapping_state;

static const char *mapping_mode_of(const char *mode)
{
    static const struct
    {
        const char *name, *mode;
    } modes[] = {{"n", "normal"},      {"normal", "normal"}, {"v", "visual"},   {"x", "visual"},
                 {"visual", "visual"}, {"o", "operator"},    {"t", "terminal"}, {"terminal", "terminal"}};
    for (u64 i = 0; i < array_count(modes); i++)
    {
        if (!strcmp(mode, modes[i].name))
        {
            return modes[i].mode;
        }
    }
    return *mode ? mode : NULL; // (another name: a mode of Rex's init.lua)
}

// the right side as it was before it was keys ("next-word", "tabnew") would be typed letter by letter; and a command
// or a name that can't work is said now, not when the key is pressed
static s32 mapping_check_rhs(const char *mode, const char *rhs)
{
    if (strlen(rhs) > 2 && normal_is_command(rhs))
    {
        fail("the right side is keys: write <Plug>(%s)", rhs);
        return -1;
    }
    char word[64]; // (in TERMINAL mode a command's name can be the shell's: echo, open)
    snprintf(word, sizeof word, "%.*s", (s32)MIN(strcspn(rhs, " "), sizeof word - 1), rhs);
    if (strcmp(mode ? mode : "", "terminal") && strlen(word) > 2 && command_find(word))
    {
        fail("the right side is keys: write :%s<CR>", rhs);
        return -1;
    }
    for (const char *at = rhs; (at = strchr(at, '<')); at++)
    {
        char name[64];
        if (!strncasecmp(at, "<Cmd>", 5) && !strcasestr(at, "<CR>"))
        {
            fail("<Cmd> needs a <CR> after its command"); // (Neovim's E1255)
            return -1;
        }
        if (key_plug_name(at, strlen(at), name, sizeof name) && !normal_is_command(name))
        {
            fail("no normal command %s (:normalcommands)", name);
            return -1;
        }
    }
    return 0;
}

static s32 mapping_index(const char *mode, const char *buffer_id, const Key *keys, s32 count)
{
    for (s32 i = 0; i < mapping_state.count; i++)
    {
        const Mapping *mapping = &mapping_state.items[i];
        if (mapping->key_count == count && !strcmp(mapping->buffer_id, buffer_id) &&
            keymap_same_mode(mapping->mode, mode) && keys_equal(mapping->keys, keys, count))
        {
            return i;
        }
    }
    return -1;
}

static void mapping_remove(s32 i)
{
    config_unref(mapping_state.items[i].lua_ref);
    mapping_state.removed_count++;
    mapping_state.count--;
    memmove(&mapping_state.items[i], &mapping_state.items[i + 1],
            sizeof *mapping_state.items * (u64)(mapping_state.count - i));
}

// a copy of it, its text too, at the end
static void mapping_push(const Mapping *mapping)
{
    Arena *arena = mapping_state.arena;
    Mapping *copy = arena_array_push(arena, mapping_state.items, mapping_state.count, mapping_state.capacity);
    *copy = *mapping;
    copy->mode = arena_copy_text(arena, mapping->mode);
    copy->lhs = arena_copy_text(arena, mapping->lhs);
    copy->rhs = arena_copy_text(arena, mapping->rhs);
    copy->desc = arena_copy_text(arena, mapping->desc);
}

static s32 mapping_set(const char *mode, const char *lhs, const MappingOptions *how)
{
    Mapping mapping = {.lua_ref = how->lua_ref, .expr = how->expr, .remap = how->remap, .nowait = how->nowait};
    mapping.key_count = keymap_parse_keys(lhs, mapping.keys);
    if (mapping.key_count < 0 || (how->rhs && mapping_check_rhs(mapping_mode_of(mode), how->rhs)))
    {
        return -1;
    }
    if (text_list_has("i c s l ia ca !", mode))
    {
        fail("there is no mode %s: n, v (or x), o, t or \"\" (every mode)", mode);
        return -1;
    }
    const char *buffer_id = how->buffer_id ? how->buffer_id : "";
    mode = mapping_mode_of(mode);
    s32 i = mapping_index(mode, buffer_id, mapping.keys, mapping.key_count);
    if (i >= 0 && how->unique)
    {
        fail("%s is mapped already", lhs); // (Neovim's E227)
        return -1;
    }
    if (i >= 0)
    {
        mapping_remove(i);
    }
    if (!mapping_state.arena)
    {
        mapping_state.arena = arena_create(16 * 1024);
    }
    copy_text(mapping.buffer_id, sizeof mapping.buffer_id, buffer_id);
    mapping.mode = mode, mapping.lhs = lhs, mapping.rhs = how->rhs, mapping.desc = how->desc;
    mapping_push(&mapping);
    return 0;
}

static bool mapping_del(const char *mode, const char *lhs, const char *buffer_id)
{
    Key keys[KEYMAP_MAX_KEYS];
    s32 count = keymap_parse_keys(lhs, keys);
    s32 i = count > 0 ? mapping_index(mapping_mode_of(mode), buffer_id, keys, count) : -1;
    if (i >= 0)
    {
        mapping_remove(i);
    }
    return i >= 0;
}

static s32 mapping_unset(const char *mode, const char *lhs)
{
    if (mapping_del(mode, lhs, ""))
    {
        return 0;
    }
    const char *word = mapping_mode_of(mode);
    char letter = word && text_list_has("normal visual operator", word) ? word[0] : 0;
    if (letter && normal_default_remove(letter, lhs))
    {
        return 0;
    }
    if (keymap_remove(mode, lhs))
    {
        return -1;
    }
    if (config_busy() != 2)
    { // (init.lua's all at once, after it)
        keymap_fetch();
    }
    return 0;
}

// what removed mappings held goes: a bufferplugin makes its own again each time a buffer's program changes
static void mapping_compact(void)
{
    Arena *old = mapping_state.arena;
    const Mapping *items = mapping_state.items;
    s32 count = mapping_state.count;
    mapping_state.arena = arena_create(16 * 1024);
    mapping_state.items = NULL;
    mapping_state.count = mapping_state.capacity = mapping_state.removed_count = 0;
    for (s32 i = 0; i < count; i++)
    {
        mapping_push(&items[i]);
    }
    arena_release(old);
}

// the buffer's own go (its buffertype changed, or it closed)
static void mapping_clear_buffer(const char *buffer_id)
{
    for (s32 i = mapping_state.count - 1; i >= 0; i--)
    {
        if (!strcmp(mapping_state.items[i].buffer_id, buffer_id))
        {
            mapping_remove(i);
        }
    }
    if (mapping_state.removed_count > mapping_state.count + 100)
    {
        mapping_compact();
    }
}

static void mapping_clear(void)
{
    for (s32 i = 0; i < mapping_state.count; i++)
    {
        config_unref(mapping_state.items[i].lua_ref);
    }
    arena_release(mapping_state.arena);
    mapping_state.arena = NULL;
    mapping_state.items = NULL;
    mapping_state.count = mapping_state.capacity = mapping_state.removed_count = 0;
}

static void mapping_forget_functions(void)
{ // (the Lua state is going away)
    for (s32 i = 0; i < mapping_state.count; i++)
    {
        mapping_state.items[i].lua_ref = 0;
    }
}

static s32 mapping_count(void)
{
    return mapping_state.count;
}

static const Mapping *mapping_at(s32 i)
{
    return &mapping_state.items[i];
}

static const Mapping *mapping_find(const char *mode, const char *buffer_id, const Key *keys, s32 count, bool *longer)
{
    const Mapping *exact = NULL;
    for (s32 i = 0; i < mapping_state.count; i++)
    {
        const Mapping *mapping = &mapping_state.items[i];
        if (mapping->key_count < count || !keys_equal(mapping->keys, keys, count) ||
            strcmp(mapping->buffer_id, buffer_id) || !keymap_same_mode(mapping->mode, mode))
        {
            continue;
        }
        if (mapping->key_count == count)
        {
            exact = mapping;
        }
        else
        {
            *longer = true;
        }
    }
    return exact;
}

static void mapping_run(const Mapping *mapping)
{
    // (what it needs is copied: it can change the mappings)
    ArenaTemp scratch = scratch_begin(NULL);
    char *rhs = arena_copy_text(scratch.arena, mapping->rhs);
    s32 lua_ref = mapping->lua_ref, count_before = mapping_state.typed_count;
    // rhs that starts with the keys mapped: those aren't mapped again, whatever remap says (Neovim's
    // recursive_mapping)
    s32 unmapped_count = !mapping->remap ? INT32_MAX : mapping->key_count;
    Key keys[KEYMAP_MAX_KEYS];
    memcpy(keys, mapping->keys, sizeof keys);
    mapping_state.typed_count = normal_count_alone();
    if (lua_ref && !mapping->expr)
    {
        normal_count_drop();
        mode_trip_done();
        s32 op = normal_operator_take();
        config_call_ref(lua_ref);
        normal_operator_apply(op);
    }
    else
    {
        rhs = lua_ref ? config_call_string(scratch.arena, lua_ref, NULL) : rhs;
        if (!rhs || !*rhs)
        { // (a function that returned nothing, or failed)
            rhs = "<Nop>";
        }
        u64 at = 0, size = strlen(rhs);
        for (s32 i = 0; unmapped_count != INT32_MAX && i < unmapped_count; i++)
        {
            Key key;
            at += key_feed_next(rhs + at, size - at, &key);
            if (at > size || !key_eq(key_spelling_normalize(key), keys[i]))
            {
                unmapped_count = 0;
            }
        }
        if (key_feed(rhs, size, unmapped_count))
        {
            notify_failure(NULL);
        }
    }
    mapping_state.typed_count = count_before;
    scratch_end(scratch);
}

static s32 mapping_typed_count(void)
{
    return mapping_state.typed_count;
}

static const char *mapping_runs(const Mapping *mapping)
{
    return mapping->rhs ? *mapping->rhs ? mapping->rhs : "<Nop>" : mapping->expr ? "(keys from Lua)" : "(Lua)";
}

static bool mapping_command_line(const Mapping *mapping, Buffer *out)
{
    const char *rhs = mapping->rhs ? mapping->rhs : "";
    u64 start = *rhs == ':' ? 1 : !strncasecmp(rhs, "<Cmd>", 5) ? 5 : 0, size = strlen(rhs);
    const char *end = start ? strcasestr(rhs, "<CR>") : NULL;
    if (!end || end + 4 != rhs + size)
    {
        return false;
    }
    buffer_append(out, rhs + start, (u64)(end - rhs) - start);
    return out->len > 0;
}

// ---------------------------------------------------------------------------
// :keys, :map and its family

// a list of what keys do, for the picker
typedef struct
{
    Arena *arena;
    const char **rows;
    s32 count, capacity;
    const char *modes; // only these ("normal visual"); NULL: every one
    const char *lhs;   // only keys that begin so; NULL: any
} KeysList;

static void keys_list_add(KeysList *list, const Key *keys, s32 key_count, const char *desc, const char *runs,
                          const char *mode, const char *source)
{
    char notation[160];
    keymap_notation(keys, key_count, notation, sizeof notation);
    if ((list->modes && mode && !text_list_has(list->modes, mode)) ||
        (list->lhs && strncmp(notation, list->lhs, strlen(list->lhs))))
    {
        return;
    }
    Buffer row = {.arena = list->arena};
    picker_cell(&row, notation);
    picker_cell(&row, desc ? desc : "");
    picker_cell(&row, runs);
    picker_cell(&row, mode ? mode : "every");
    picker_cell(&row, source);
    buffer_append_byte(&row, 0);
    *arena_array_push(list->arena, list->rows, list->count, list->capacity) = (char *)row.p;
}

// what the keys do, in the order they are looked at: the focused buffer's own, the user's, Rex's and the defaults
static s32 keys_pick(const char *modes, const char *lhs)
{
    char prefix[160] = "";
    Key keys[KEYMAP_MAX_KEYS] = {0};
    s32 key_count = lhs ? keymap_parse_keys(lhs, keys) : 0;
    if (key_count < 0)
    {
        return -1;
    }
    keymap_notation(keys, key_count, prefix, sizeof prefix);
    KeysList list = {.arena = arena_create(64 * 1024), .modes = modes, .lhs = lhs ? prefix : NULL};
    char own[96];
    buffertype_of(pane_focused(), own, sizeof own);
    for (s32 pass = 0; pass < 2; pass++)
    {
        for (s32 i = 0; i < mapping_state.count; i++)
        {
            const Mapping *mapping = &mapping_state.items[i];
            if (pass == 0 ? strcmp(mapping->buffer_id, app.focused_buffer) || !mapping->buffer_id[0]
                          : mapping->buffer_id[0])
            {
                continue;
            }
            char source[160];
            snprintf(source, sizeof source, "this buffer (%s)", own);
            keys_list_add(&list, mapping->keys, mapping->key_count, mapping->desc, mapping_runs(mapping), mapping->mode,
                          pass ? KEYMAP_SOURCE_USER : source);
        }
    }
    for (s32 i = 0; i < keymap_count(); i++)
    {
        KeymapInfo info;
        if (keymap_get(i, &info))
        {
            char runs[240];
            action_title(info.action, info.args, runs, sizeof runs);
            keys_list_add(&list, info.key_list, info.key_count, info.desc, runs, info.ok ? info.mode : "unused",
                          info.source ? info.source : "");
        }
    }
    if (!list.count)
    {
        arena_release(list.arena);
        fail("no mapping found"); // (Neovim's words)
        return -1;
    }
    PickerOptions o = {.prompt = "key ",
                       .titles = "key\tdescription\truns\tmode\tfrom",
                       .keys = {{"<CR>", "close"}},
                       .arena = list.arena};
    return picker_open(list.rows, list.count, &o, NULL, NULL, 0);
}

static s32 command_keys(Args *a)
{
    return keys_pick(NULL, NULL);
}

// the modes of a command of :map's family, by its first letter: letters for mapping_set
static const char *command_map_modes(const char *name)
{
    return name[0] == 'm' || !strcmp(name, "noremap") || !strcmp(name, "unmap") ? "nvo"
           : name[0] == 'n'                                                     ? "n"
           : name[0] == 'o'                                                     ? "o"
           : name[0] == 't'                                                     ? "t"
                                                                                : "v";
}

// :map [<nowait> <unique> <buffer> <silent>] LHS RHS (Neovim's :map-arguments; <expr> needs a function: Lua)
static s32 command_map(Args *a)
{
    const char *modes = command_map_modes(a->argv[0]);
    MappingOptions how = {.remap = !strstr(a->argv[0], "nore")};
    const char *rest = a->rest ? a->rest : "";
    for (bool more = true; more;)
    {
        u64 size = strcspn(rest, " ");
        more = true;
        if (size == 8 && !strncasecmp(rest, "<nowait>", size))
        {
            how.nowait = true;
        }
        else if (size == 8 && !strncasecmp(rest, "<unique>", size))
        {
            how.unique = true;
        }
        else if (size == 8 && !strncasecmp(rest, "<buffer>", size))
        {
            how.buffer_id = app.focused_buffer;
        }
        else if (size != 8 || strncasecmp(rest, "<silent>", size))
        {
            more = false;
        }
        if (more)
        {
            rest += size, rest += strspn(rest, " ");
        }
    }
    char lhs[160];
    u64 size = strcspn(rest, " ");
    snprintf(lhs, sizeof lhs, "%.*s", (s32)MIN(size, sizeof lhs - 1), rest);
    how.rhs = rest + size + strspn(rest + size, " ");
    if (!*how.rhs)
    { // (Neovim's :map and :map LHS list)
        return keys_pick(modes[1]          ? "normal visual operator"
                         : modes[0] == 'n' ? "normal"
                         : modes[0] == 'v' ? "visual"
                         : modes[0] == 'o' ? "operator"
                                           : "terminal",
                         *lhs ? lhs : NULL);
    }
    if (how.buffer_id && (modes[0] == 't' || !how.buffer_id[0]))
    {
        fail("a buffer's own keys are normal mode's");
        return -1;
    }
    for (const char *mode = modes; *mode; mode++)
    {
        char letter[2] = {*mode, 0};
        if (mapping_set(letter, lhs, &how))
        {
            return -1;
        }
    }
    return 0;
}

static s32 command_unmap(Args *a)
{
    if (!a->rest)
    {
        fail("which keys");
        return -1;
    }
    const char *modes = command_map_modes(a->argv[0]);
    bool any = false;
    for (const char *mode = modes; *mode; mode++)
    {
        char letter[2] = {*mode, 0};
        any |= mapping_del(letter, a->rest, "");
    }
    if (!any && modes[1])
    { // (:unmap takes :map's mappings; a default key goes from a mode by its name)
        fail("no such mapping: %s", a->rest);
        return -1;
    }
    char letter[2] = {modes[0], 0};
    return any ? 0 : mapping_unset(letter, a->rest);
}
