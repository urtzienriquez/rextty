// Options: rextty.opt.<name>. Every option is one row of the table `options`: its name, its
// kind, the field of Options it sets, and what it allows. Reading, setting, the errors and the
// completion all go through the table; the defaults are in options_default().

typedef enum
{
    OPTION_BOOL,     // true or false
    OPTION_INTEGER,  // a whole number from min to max
    OPTION_NUMBER,   // a number from min to max
    OPTION_WORDS,    // one of `words`; the field holds its index
    OPTION_KEY,      // a key, in any notation ("<C-b>", "ctrl+b", " ")
    OPTION_TEXT,     // text, at most `max` bytes
    OPTION_FUNCTION, // a Lua function or nil
    OPTION_THEME,    // a theme's name, or {dark = NAME, light = NAME}, or false (none)
} OptionKind;

typedef enum
{
    OPTION_CHANGES_SCREEN, // drawn again (every option)
    OPTION_CHANGES_LAYOUT, // the panes are laid out again
    OPTION_CHANGES_KEYMAP, // the keymap is resolved again
    OPTION_CHANGES_THEME,  // the theme is shown again
    OPTION_CHANGES_FONT,   // the front end loads its font again
} OptionChanges;

typedef struct
{
    const char *name;
    OptionKind kind;
    u64 offset; // of its field in Options
    f64 min, max;
    const char *words; // OPTION_WORDS: the words, by the field's values
    bool false_is_min; // false sets min (an integer or number) or the first word (words): "off"
    OptionChanges changes;
} Option;

#define FIELD(field) offsetof(Options, field)

// clang-format off
static const Option options[] = {
    // name                   kind             field                            min   max     words                   false_is_min  changes
    {"leader",                OPTION_KEY,      FIELD(leader),                   0,    0,      NULL,                   false, OPTION_CHANGES_KEYMAP},
    {"mouse",                 OPTION_BOOL,     FIELD(mouse),                    0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"mouse_hide_while_typing", OPTION_BOOL,   FIELD(mouse_hide_while_typing),  0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"paste_protection",      OPTION_BOOL,     FIELD(paste_protection),         0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"resize_overlay",        OPTION_BOOL,     FIELD(resize_overlay),           0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"scrollbar",             OPTION_BOOL,     FIELD(scrollbar),                0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"minimum_contrast",      OPTION_NUMBER,   FIELD(minimum_contrast),         1,    21,     NULL,                   true,  OPTION_CHANGES_SCREEN},
    {"bar",                   OPTION_WORDS,    FIELD(bar),                      0,    0,      "off top bottom",       true,  OPTION_CHANGES_LAYOUT},
    {"activity_marks",        OPTION_BOOL,     FIELD(activity_marks),           0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"activity_agents",       OPTION_TEXT,     FIELD(activity_agents),          0,    255,    NULL,                   false, OPTION_CHANGES_SCREEN},
    {"bar_right",             OPTION_FUNCTION, FIELD(bar_right_ref),            0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"tab_title",             OPTION_FUNCTION, FIELD(tab_title_ref),            0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"tab_base_index",        OPTION_INTEGER,  FIELD(tab_base_index),           0,    9,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"window_borders",          OPTION_WORDS,    FIELD(window_borders),             0,    0,      "heavy thin",           false, OPTION_CHANGES_SCREEN},
    {"window_resize_step",      OPTION_INTEGER,  FIELD(window_resize_step),         1,    1000,   NULL,                   false, OPTION_CHANGES_SCREEN},
    {"window_dim_unfocused",    OPTION_NUMBER,   FIELD(window_dim_unfocused),       0,    1,      NULL,                   true,  OPTION_CHANGES_SCREEN},
    {"hidden",           OPTION_BOOL,     FIELD(hidden),              0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"minibuffer_lines",      OPTION_INTEGER,  FIELD(minibuffer_lines),         1,    50,     NULL,                   false, OPTION_CHANGES_SCREEN},
    {"clue_delay_ms",         OPTION_INTEGER,  FIELD(clue_delay_ms),            -1,   60000,  NULL,                   true,  OPTION_CHANGES_SCREEN},
    {"start_mode",            OPTION_WORDS,    FIELD(start_mode),               0,    0,      "normal terminal",      false, OPTION_CHANGES_SCREEN},
    {"scroll_enters_normal",  OPTION_BOOL,     FIELD(scroll_enters_normal),     0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"yank_enters_terminal",  OPTION_BOOL,     FIELD(yank_enters_terminal),     0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"yank_highlight_ms",     OPTION_INTEGER,  FIELD(yank_highlight_ms),        0,    10000,  NULL,                   true,  OPTION_CHANGES_SCREEN},
    {"undo_seconds",          OPTION_INTEGER,  FIELD(undo_seconds),             0,    600,    NULL,                   true,  OPTION_CHANGES_SCREEN},
    {"confirm_kill",          OPTION_BOOL,     FIELD(confirm_kill),             0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"title",                 OPTION_BOOL,     FIELD(title),                    0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"notify_desktop",        OPTION_BOOL,     FIELD(notify_desktop),           0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"notify_command_seconds", OPTION_INTEGER, FIELD(notify_command_seconds),   0,    86400,  NULL,                   true,  OPTION_CHANGES_SCREEN},
    {"remote_control",        OPTION_WORDS,    FIELD(remote_control),           0,    0,      "off view all",         true,  OPTION_CHANGES_SCREEN},
    {"shell",                 OPTION_TEXT,     FIELD(shell),                    0,    255,    NULL,                   false, OPTION_CHANGES_SCREEN},
    {"shell_integration",     OPTION_BOOL,     FIELD(shell_integration),        0,    0,      NULL,                   false, OPTION_CHANGES_SCREEN},
    {"theme",                 OPTION_THEME,    0,                               0,    0,      NULL,                   false, OPTION_CHANGES_THEME},
    {"font_family",           OPTION_TEXT,     FIELD(font_family),              0,    127,    NULL,                   false, OPTION_CHANGES_FONT},
    {"font_size",             OPTION_NUMBER,   FIELD(font_size),                4,    96,     NULL,                   false, OPTION_CHANGES_FONT},
    {"font_features",         OPTION_TEXT,     FIELD(font_features),            0,    255,    NULL,                   false, OPTION_CHANGES_FONT},
};

// clang-format on

#undef FIELD

static void options_default(void)
{
    Options *o = &app.opt;
    *o = (Options){0};
    o->leader = (Key){' ', 0};
    o->mouse = true;
    o->mouse_hide_while_typing = true;
    o->paste_protection = true;
    o->resize_overlay = true;
    o->scrollbar = true;
    o->activity_marks = true;
    o->minimum_contrast = 1; // (off: Ghostty's default)
    o->bar = 0;
    o->title = true;
    o->notify_desktop = true;
    o->remote_control = REMOTE_VIEW;
    o->hidden = true;
    o->undo_seconds = 300;
    o->tab_base_index = 1;
    o->window_resize_step = 5;
    o->confirm_kill = true;
    o->window_borders = BORDERS_THIN;
    o->minibuffer_lines = 10;
    o->window_dim_unfocused = 0.40;
    o->scroll_enters_normal = true;
    o->yank_enters_terminal = false;
    o->yank_highlight_ms = 150; // (Neovim's vim.hl.on_yank)
    o->start_mode = MODE_NORMAL;
    o->clue_delay_ms = 500;
    o->shell_integration = true;
    copy_text(o->font_family, sizeof o->font_family, "JetBrainsMono Nerd Font"); // (Ghostty's)
    o->font_size = 13;
    options_default_colors(o);
    frontend_option_defaults(o);
}

static void options_default_colors(Options *o)
{
    o->c_bar_bg = COLOR_HEX(0x07080d);
    o->c_bar_fg = COLOR_HEX(0x7d8086);
    o->c_tab_bg = COLOR_HEX(0x17191e);
    o->c_tab_fg = COLOR_HEX(0xcdb779);
    o->c_session = COLOR_HEX(0xe6e6e6);
    o->c_border = COLOR_HEX(0x4f5258);
    o->c_border_active = COLOR_HEX(0xcdb779);
    o->c_message = COLOR_HEX(0xe6e6e6);
    o->c_warn = COLOR_HEX(0xe0904a); // (orange: messages' own accent, c_border_active, is already gold)
    o->c_error = COLOR_HEX(0xe06c75);
    o->c_ok = COLOR_HEX(0x98c379);
    o->c_select = COLOR_HEX(0x1f2127);
    o->c_match = COLOR_HEX(0x6fc6c5);
    o->c_search = COLOR_HEX(0x4a4430);
    o->c_search_current = COLOR_HEX(0xcdb779);
    o->c_mode_text = COLOR_HEX(0xe6e6e6);
    o->c_mode_terminal = COLOR_HEX(0x6fc6c5);
    o->c_mode_visual = COLOR_HEX(0xc678dd);
}

static const char *options_name(s32 index)
{
    return index >= 0 && (u64)index < array_count(options) ? options[index].name : NULL;
}

static const Option *options_find(const char *name)
{
    for (u64 i = 0; i < array_count(options); i++)
    {
        if (!strcmp(options[i].name, name))
        {
            return &options[i];
        }
    }
    return NULL;
}

// the word at `index` of a list of words
static bool options_word(const char *words, s32 index, char *word, u64 size)
{
    for (s32 i = 0; *words; i++)
    {
        u64 length = strcspn(words, " ");
        if (i == index)
        {
            snprintf(word, size, "%.*s", (s32)length, words);
            return true;
        }
        words += length;
        words += *words == ' ';
    }
    return false;
}

static s32 options_get(lua_State *lua)
{
    const char *name = luaL_checkstring(lua, 2);
    const Option *option = options_find(name);
    if (!option)
    {
        return luaL_error(lua, "unknown option '%s'", name);
    }
    void *field = (char *)&app.opt + option->offset;
    switch (option->kind)
    {
        case OPTION_BOOL: {
            lua_pushboolean(lua, *(bool *)field);
            break;
        }
        case OPTION_INTEGER: {
            lua_pushinteger(lua, *(s32 *)field);
            break;
        }
        case OPTION_NUMBER: {
            lua_pushnumber(lua, *(f64 *)field);
            break;
        }
        case OPTION_WORDS: {
            char word[32] = "";
            options_word(option->words, *(s32 *)field, word, sizeof word);
            lua_pushstring(lua, word);
            break;
        }
        case OPTION_KEY: {
            char key[48];
            key_spelling_name(key_spelling_normalize(*(Key *)field), key, sizeof key);
            lua_pushstring(lua, key);
            break;
        }
        case OPTION_TEXT: {
            lua_pushstring(lua, (char *)field);
            break;
        }
        case OPTION_FUNCTION: {
            s32 ref = *(s32 *)field;
            if (ref)
            {
                lua_rawgeti(lua, LUA_REGISTRYINDEX, ref);
            }
            else
            {
                lua_pushnil(lua);
            }
            break;
        }
        case OPTION_THEME: {
            if (!app.opt.theme_dark[0] && !app.opt.theme_light[0])
            {
                lua_pushnil(lua);
            }
            else if (!strcmp(app.opt.theme_dark, app.opt.theme_light))
            {
                lua_pushstring(lua, app.opt.theme_dark);
            }
            else
            {
                lua_createtable(lua, 0, 2);
                lua_pushstring(lua, app.opt.theme_dark), lua_setfield(lua, -2, "dark");
                lua_pushstring(lua, app.opt.theme_light), lua_setfield(lua, -2, "light");
            }
            break;
        }
    }
    return 1;
}

// a whole number or number in the option's range (false: its "off" value), or a Lua error
static f64 options_number(lua_State *lua, const Option *option, bool whole)
{
    if (option->false_is_min && lua_isboolean(lua, 3) && !lua_toboolean(lua, 3))
    {
        return option->min;
    }
    f64 value = lua_isnumber(lua, 3) ? lua_tonumber(lua, 3) : NAN;
    if (!(value >= option->min && value <= option->max) || (whole && value != floor(value)))
    {
        luaL_error(lua, "%s: %s from %g to %g%s", option->name, whole ? "a whole number" : "a number", option->min,
                   option->max, option->false_is_min ? ", or false" : "");
    }
    return value;
}

static s32 options_set(lua_State *lua)
{
    const char *name = luaL_checkstring(lua, 2);
    const Option *option = options_find(name);
    if (!option)
    {
        return luaL_error(lua, "unknown option '%s'", name);
    }
    char theme_was_dark[sizeof app.opt.theme_dark] = "", theme_was_light[sizeof app.opt.theme_light] = "";
    void *field = (char *)&app.opt + option->offset;
    switch (option->kind)
    {
        case OPTION_BOOL: {
            if (!lua_isboolean(lua, 3))
            {
                return luaL_error(lua, "%s: true or false", name);
            }
            *(bool *)field = lua_toboolean(lua, 3);
            break;
        }
        case OPTION_INTEGER: {
            *(s32 *)field = (s32)options_number(lua, option, true);
            break;
        }
        case OPTION_NUMBER: {
            *(f64 *)field = options_number(lua, option, false);
            break;
        }
        case OPTION_WORDS: {
            bool off = option->false_is_min && lua_isboolean(lua, 3) && !lua_toboolean(lua, 3);
            const char *given = off ? NULL : lua_tostring(lua, 3);
            char word[32];
            s32 index = off ? 0 : -1;
            for (s32 i = 0; !off && given && options_word(option->words, i, word, sizeof word); i++)
            {
                if (!strcmp(word, given))
                {
                    index = i;
                }
            }
            if (index < 0)
            {
                return luaL_error(lua, "%s: one of %s%s", name, option->words,
                                  option->false_is_min ? ", or false" : "");
            }
            *(s32 *)field = index;
            break;
        }
        case OPTION_KEY: {
            const char *given = luaL_checkstring(lua, 3);
            char spelled[64];
            Key key;
            if (!key_spelling_from_any(given, spelled, sizeof spelled) || !key_spelling_parse(spelled, &key))
            {
                return luaL_error(lua, "%s: not a key, '%s'", name, given);
            }
            *(Key *)field = key;
            break;
        }
        case OPTION_TEXT: {
            const char *given = lua_isnil(lua, 3) ? "" : luaL_checkstring(lua, 3);
            if (strlen(given) > (u64)option->max)
            {
                return luaL_error(lua, "%s: at most %g bytes", name, option->max);
            }
            snprintf((char *)field, (u64)option->max + 1, "%s", given);
            break;
        }
        case OPTION_FUNCTION: {
            if (!lua_isnil(lua, 3) && !lua_isfunction(lua, 3))
            {
                return luaL_error(lua, "%s: a function or nil", name);
            }
            s32 *ref = field;
            config_unref(*ref);
            *ref = 0;
            if (lua_isfunction(lua, 3))
            {
                lua_pushvalue(lua, 3);
                *ref = luaL_ref(lua, LUA_REGISTRYINDEX);
            }
            break;
        }
        case OPTION_THEME: {
            char dark[64] = "", light[64] = "";
            if (lua_type(lua, 3) == LUA_TSTRING)
            {
                copy_text(dark, sizeof dark, lua_tostring(lua, 3));
                copy_text(light, sizeof light, dark);
            }
            else if (lua_istable(lua, 3))
            {
                lua_getfield(lua, 3, "dark");
                lua_getfield(lua, 3, "light");
                if (lua_type(lua, -2) != LUA_TSTRING || lua_type(lua, -1) != LUA_TSTRING)
                {
                    return luaL_error(lua, "theme: {dark = NAME, light = NAME}, both names");
                }
                copy_text(dark, sizeof dark, lua_tostring(lua, -2));
                copy_text(light, sizeof light, lua_tostring(lua, -1));
                lua_pop(lua, 2);
            }
            else if (!lua_isnil(lua, 3) && !(lua_isboolean(lua, 3) && !lua_toboolean(lua, 3)))
            {
                return luaL_error(lua, "theme: a theme's name, {dark = NAME, light = NAME}, or false");
            }
            copy_text(theme_was_dark, sizeof theme_was_dark, app.opt.theme_dark);
            copy_text(theme_was_light, sizeof theme_was_light, app.opt.theme_light);
            copy_text(app.opt.theme_dark, sizeof app.opt.theme_dark, dark);
            copy_text(app.opt.theme_light, sizeof app.opt.theme_light, light);
            break;
        }
    }
    switch (option->changes)
    {
        case OPTION_CHANGES_SCREEN: {
            break;
        }
        case OPTION_CHANGES_LAYOUT: {
            view_relayout();
            break;
        }
        case OPTION_CHANGES_KEYMAP: {
            if (config_busy() != 2)
            {
                keymap_fetch(); // (init.lua: once it has run)
            }
            break;
        }
        case OPTION_CHANGES_THEME: {
            if (theme_apply()) // (at once, in init.lua too, as :colorscheme: rextty.color.set after it changes it)
            {
                char message[512];
                take_error(message, sizeof message);
                if (option->kind == OPTION_THEME)
                { // (the theme shown stays: a later light or dark switch doesn't fail again on the name)
                    copy_text(app.opt.theme_dark, sizeof app.opt.theme_dark, theme_was_dark);
                    copy_text(app.opt.theme_light, sizeof app.opt.theme_light, theme_was_light);
                    theme_apply();
                    clear_error();
                }
                return luaL_error(lua, "%s", message);
            }
            break;
        }
        case OPTION_CHANGES_FONT: {
            if (config_busy() != 2)
            {
                frontend_font_changed(); // (init.lua: once, after it)
            }
            break;
        }
    }
    app_redraw_all();
    return 0;
}

// ---------------------------------------------------------------------------
// :set, as Neovim's: `:set name?` shows it, `:set name=value` sets it, `:set name` turns it on (one that is true or
// false; any other: shows it), `:set noname` turns it off. Values go through rextty.opt's own checks.

static void options_value_text(s32 index, char *text, u64 size)
{
    const Option *option = &options[index];
    void *field = (char *)&app.opt + option->offset;
    switch (option->kind)
    {
        case OPTION_BOOL: {
            snprintf(text, size, "%s", *(bool *)field ? "true" : "false");
            break;
        }
        case OPTION_INTEGER: {
            s32 value = *(s32 *)field;
            if (option->false_is_min && value == (s32)option->min)
            {
                snprintf(text, size, "false");
            }
            else
            {
                snprintf(text, size, "%d", value);
            }
            break;
        }
        case OPTION_NUMBER: {
            f64 value = *(f64 *)field;
            if (option->false_is_min && value == option->min)
            {
                snprintf(text, size, "false");
            }
            else
            {
                snprintf(text, size, "%g", value);
            }
            break;
        }
        case OPTION_WORDS: {
            options_word(option->words, *(s32 *)field, text, size);
            break;
        }
        case OPTION_KEY: {
            key_spelling_name(key_spelling_normalize(*(Key *)field), text, size);
            break;
        }
        case OPTION_TEXT: {
            snprintf(text, size, "%s", (char *)field);
            break;
        }
        case OPTION_FUNCTION: {
            snprintf(text, size, "%s", *(s32 *)field ? "a Lua function" : "none");
            break;
        }
        case OPTION_THEME: {
            if (!app.opt.theme_dark[0] && !app.opt.theme_light[0])
            {
                snprintf(text, size, "false");
            }
            else if (!strcmp(app.opt.theme_dark, app.opt.theme_light))
            {
                snprintf(text, size, "%s", app.opt.theme_dark);
            }
            else
            {
                snprintf(text, size, "{dark = %s, light = %s}", app.opt.theme_dark, app.opt.theme_light);
            }
            break;
        }
    }
}

// one option set from :set's text (NULL value: false), through rextty.opt's __newindex
static s32 options_set_text(const Option *option, const char *value)
{
    if (option->kind == OPTION_FUNCTION)
    {
        fail("%s: a Lua function: rextty.opt.%s = function() ... end", option->name, option->name);
        return -1;
    }
    lua_State *l = config_state();
    if (!l)
    {
        fail("Lua isn't running");
        return -1;
    }
    lua_pushcfunction(l, options_set);
    lua_pushnil(l);
    lua_pushstring(l, option->name);
    bool text = option->kind == OPTION_TEXT || option->kind == OPTION_KEY;
    if (!value)
    {
        lua_pushboolean(l, false);
    }
    else if (!text && (!strcmp(value, "true") || !strcmp(value, "false")))
    {
        lua_pushboolean(l, !strcmp(value, "true"));
    }
    else
    {
        lua_pushstring(l, value); // (a number in text: rextty.opt takes it as the number)
    }
    if (lua_pcall(l, 3, 0, 0) != 0)
    {
        fail("%s", lua_tostring(l, -1));
        lua_pop(l, 1);
        return -1;
    }
    return 0;
}

// the next word of :set's line into word (a backslash keeps a space or a backslash, as in Neovim); where the line
// goes on, NULL at its end
static const char *options_next_word(const char *line, char *word, u64 size)
{
    while (*line == ' ' || *line == '\t')
    {
        line++;
    }
    if (!*line)
    {
        return NULL;
    }
    u64 used = 0;
    for (; *line && *line != ' ' && *line != '\t'; line++)
    {
        if (*line == '\\' && (line[1] == ' ' || line[1] == '\\'))
        {
            line++;
        }
        if (used + 1 < size)
        {
            word[used++] = *line;
        }
    }
    word[used] = 0;
    return line;
}

// "name=value" (bool: "name" or "noname"), as :set shows it, appended to a message
static void options_show(Buffer *message, const Option *option)
{
    char value[300];
    options_value_text((s32)(option - options), value, sizeof value);
    if (message->len)
    {
        buffer_append_text(message, "  ");
    }
    if (option->kind == OPTION_BOOL)
    {
        buffer_printf(message, "%s%s", strcmp(value, "true") ? "no" : "", option->name);
    }
    else
    {
        buffer_printf(message, "%s=%s", option->name, value);
    }
}

// :set's list: enter types `:set NAME=VALUE` to change it
static void options_on_chosen(void *context, s32 index, const char *query, const char *key)
{
    if (index < 0 || (u64)index >= array_count(options))
    {
        return;
    }
    char value[300], line[700];
    options_value_text(index, value, sizeof value);
    u64 used = (u64)snprintf(line, sizeof line, "set %s=", options[index].name);
    for (const char *c = value; *c && used + 3 < sizeof line; c++)
    {
        if (*c == ' ' || *c == '\\')
        {
            line[used++] = '\\';
        }
        line[used++] = *c;
    }
    line[used] = 0;
    command_line(line);
}

static s32 command_set(Args *a)
{
    const char *line = a->rest ? a->rest : "";
    char word[600];
    if (!options_next_word(line, word, sizeof word))
    { // every option and its value, to choose one to change (Neovim's :options)
        Buffer list = {0};
        for (u64 i = 0; i < array_count(options); i++)
        {
            char value[300];
            options_value_text((s32)i, value, sizeof value);
            draw_text_cell(&list, options[i].name, 22);
            buffer_printf(&list, "  %s\n", value);
        }
        PickerOptions o = {.prompt = "option ", .hint = "enter: change it"};
        s32 result = ui_pick_text((char *)list.p, list.len, &o, options_on_chosen, NULL, 0);
        buffer_free(&list);
        return result;
    }
    Buffer message = {0};
    s32 result = 0;
    while (result == 0 && (line = options_next_word(line, word, sizeof word)) != NULL)
    {
        char *equals = strchr(word, '=');
        u64 length = strlen(word);
        bool ask = !equals && length > 1 && word[length - 1] == '?';
        if (equals)
        {
            *equals = 0;
        }
        if (ask)
        {
            word[length - 1] = 0;
        }
        const Option *option = options_find(word);
        bool off = false;
        if (!option && !equals && !ask && !strncmp(word, "no", 2))
        {
            option = options_find(word + 2);
            off = option != NULL;
            if (off && option->kind != OPTION_BOOL && !option->false_is_min && option->kind != OPTION_THEME)
            {
                fail("%s can't be off: :set %s=VALUE", option->name, option->name);
                result = -1;
                break;
            }
        }
        if (!option)
        {
            fail("no option %s (:set lists them)", word);
            result = -1;
        }
        else if (equals)
        {
            result = options_set_text(option, equals + 1);
        }
        else if (off)
        {
            result = options_set_text(option, NULL);
        }
        else if (!ask && option->kind == OPTION_BOOL)
        {
            result = options_set_text(option, "true");
        }
        else
        {
            options_show(&message, option);
        }
    }
    if (message.len)
    {
        notify(false, "%.*s", (s32)message.len, (char *)message.p);
    }
    buffer_free(&message);
    return result;
}

// the options and their values, for :set's completion; with_off: noNAME too, for those that can be off
static void options_complete(bool with_off)
{
    for (u64 i = 0; i < array_count(options); i++)
    {
        char value[300];
        options_value_text((s32)i, value, sizeof value);
        picker_complete_add(options[i].name, value);
        const Option *option = &options[i];
        if (with_off && (option->kind == OPTION_BOOL || option->false_is_min || option->kind == OPTION_THEME))
        {
            char off[80];
            snprintf(off, sizeof off, "no%s", option->name);
            picker_complete_add(off, "off");
        }
    }
}

// the values an option takes, for :set NAME=; its own first (in the arena: the theme names)
static void options_complete_values(Arena *arena, const char *name)
{
    const Option *option = options_find(name);
    if (!option)
    {
        return;
    }
    char value[300], escaped[600];
    options_value_text((s32)(option - options), value, sizeof value);
    u64 used = 0;
    for (const char *c = value; *c && used + 3 < sizeof escaped; c++)
    { // (as :set takes it: a backslash keeps a space)
        if (*c == ' ' || *c == '\\')
        {
            escaped[used++] = '\\';
        }
        escaped[used++] = *c;
    }
    escaped[used] = 0;
    switch (option->kind)
    {
        case OPTION_BOOL: {
            picker_complete_add("true", strcmp(value, "true") ? NULL : "(now)");
            picker_complete_add("false", strcmp(value, "false") ? NULL : "(now)");
            return;
        }
        case OPTION_WORDS: {
            char word[32];
            for (s32 i = 0; options_word(option->words, i, word, sizeof word); i++)
            {
                picker_complete_add(word, strcmp(word, value) ? NULL : "(now)");
            }
            break;
        }
        case OPTION_THEME: {
            char **names;
            s32 count = theme_names(arena, &names);
            for (s32 i = 0; i < count; i++)
            {
                picker_complete_add(names[i], strcmp(names[i], value) ? "theme" : "theme (now)");
            }
            break;
        }
        case OPTION_INTEGER:
        case OPTION_NUMBER:
        case OPTION_KEY:
        case OPTION_TEXT: {
            if (strcmp(value, "false") != 0)
            {
                picker_complete_add(escaped, "(now)");
            }
            break;
        }
        case OPTION_FUNCTION: {
            return; // (Lua only)
        }
    }
    if (option->false_is_min || option->kind == OPTION_THEME)
    {
        picker_complete_add("false", strcmp(value, "false") ? "off" : "off (now)");
    }
}
