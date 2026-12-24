// The help (help.c and doc/*.txt): every tag once, every link to a tag, and a tag for everything rextty has, so the
// help can't fall behind the code: each command, option, action, NORMAL command and key, Lua function and event.

#include "../src/rextty.c"
#include "frontend_none.c"

static bool has_tag(const char *name)
{
    return help_tag_find(name, false) >= 0;
}

static void expect_tag(const char *kind, const char *name)
{
    char what[300];
    snprintf(what, sizeof what, "%s has no *%s* in the help", kind, name);
    CHECK(what, has_tag(name));
}

static void check_tags_unique(void)
{
    for (s32 i = 0; i < help_state.tag_count; i++)
    {
        for (s32 j = i + 1; j < help_state.tag_count; j++)
        {
            if (!strcmp(help_state.tags[i].name, help_state.tags[j].name))
            {
                char what[300];
                snprintf(what, sizeof what, "*%s* twice (%s and %s)", help_state.tags[i].name,
                         help_pages[MIN(help_state.tags[i].page, (s32)array_count(help_pages) - 1)].name,
                         help_state.tags[j].page < (s32)array_count(help_pages)
                             ? help_pages[help_state.tags[j].page].name
                             : "index.txt");
                CHECK(what, false);
            }
        }
    }
}

// every |link| in a text names a tag
static void check_links(const char *page, const char *text)
{
    for (const char *s = text; (s = strchr(s, '|')); s++)
    {
        u64 size = help_mark_starts(text, s) ? help_mark_size(s + 1, '|') : 0;
        if (!size)
        {
            continue;
        }
        char name[HELP_MAX_TAG];
        snprintf(name, sizeof name, "%.*s", (s32)size, s + 1);
        char what[300];
        snprintf(what, sizeof what, "%s: |%s| links to no tag", page, name);
        CHECK(what, has_tag(name));
        s += size + 1;
    }
}

// a NORMAL key's tag, as Neovim names them: the keys, "v_" before one only for selecting, "yy" for y after y ("g~~"
// for ~ after g~, "guu", "gUU"), and "star" for *
static void check_normal_key(const char *modes, const char *lhs)
{
    char tag[64];
    if (!strcmp(lhs, "*"))
    {
        copy_text(tag, sizeof tag, "star");
    }
    else if (!strcmp(modes, "v"))
    {
        snprintf(tag, sizeof tag, "v_%s", lhs);
    }
    else if (!strcmp(modes, "o") && strchr("~uU", lhs[0]))
    {
        snprintf(tag, sizeof tag, "g%s%s", lhs, lhs);
    }
    else if (!strcmp(modes, "o"))
    {
        snprintf(tag, sizeof tag, "%s%s", lhs, lhs);
    }
    else
    {
        copy_text(tag, sizeof tag, lhs);
    }
    expect_tag("a NORMAL key", tag);
}

// every function of the rextty Lua module, and its other fields
static void check_lua_module(void)
{
    app_clean = true;
    config_setup();
    lua_State *l = config_lua;
    lua_getglobal(l, "rextty");
    lua_pushnil(l);
    while (lua_next(l, -2))
    { // (key at -2, value at -1)
        char tag[128];
        const char *key = lua_tostring(l, -2);
        if (lua_isfunction(l, -1))
        {
            snprintf(tag, sizeof tag, "rextty.%s()", key);
            expect_tag("a Lua function", tag);
        }
        else if (lua_istable(l, -1) && strcmp(key, "opt") != 0)
        {
            lua_pushnil(l);
            while (lua_next(l, -2))
            {
                if (lua_isfunction(l, -1))
                {
                    snprintf(tag, sizeof tag, "rextty.%s.%s()", key, lua_tostring(l, -2));
                    expect_tag("a Lua function", tag);
                }
                lua_pop(l, 1);
            }
        }
        else
        {
            snprintf(tag, sizeof tag, "rextty.%s", key);
            expect_tag("a field of the Lua module", tag);
        }
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    for (u64 i = 0; i < array_count(autocmd_events); i++)
    {
        expect_tag("an autocmd event", autocmd_events[i].name);
    }
}

static void check_lookup(void)
{
    struct
    {
        const char *topic, *want;
    } cases[] = {
        {"", "help.txt"},
        {":tabnew", ":tabnew"},
        {"tabnew", ":tabnew"},
        {"'leader'", "'leader'"},
        {"leader", "'leader'"},
        {"LEADER", "'leader'"},
        {"rextty.keymap.set", "rextty.keymap.set()"},
        {"pane.split", "pane.split"},
        {"gx", "gx"},
        {"keymap.del", "rextty.keymap.del()"},
    };
    for (u64 i = 0; i < array_count(cases); i++)
    {
        s32 tag = help_lookup(cases[i].topic);
        char what[300];
        snprintf(what, sizeof what, "help '%s' finds %s, want %s", cases[i].topic, help_tag_name(tag), cases[i].want);
        CHECK(what, tag >= 0 && !strcmp(help_tag_name(tag), cases[i].want));
    }
    clear_error();
    CHECK("an unknown topic fails", help_lookup("qqqzzzxxx") < 0 && strstr(error_message(), "no help for qqqzzzxxx"));
    clear_error();
    CHECK("an unknown topic names the closest", help_lookup("tabnw") < 0 && strstr(error_message(), "closest"));
    clear_error();

    // K's word, from the text around it
    struct
    {
        const char *word, *want;
    } words[] = {{"|:tabnew|", ":tabnew"}, {"'leader'.", "'leader'"}, {"rextty.keymap.set(),", "rextty.keymap.set()"}};
    for (u64 i = 0; i < array_count(words); i++)
    {
        char what[300];
        snprintf(what, sizeof what, "K on %s", words[i].word);
        CHECK(what, !strcmp(help_tag_name(help_word_tag(words[i].word)), words[i].want));
    }
}

static void check_rendering(void)
{
    Buffer b = {0};
    help_render_page(&b, "See |options.txt| and *tag*, `code` {arg} <CR>.\nAn example: >\n    :help\n<\nafter\n", true);
    buffer_append_byte(&b, 0);
    const char *text = (const char *)b.p;
    CHECK("a link is an OSC 8 link", strstr(text, "\x1b]8;;rextty-help:options.txt\x1b\\") != NULL);
    CHECK("a link's bars are gone", !strstr(text, "|options.txt|"));
    CHECK("a tag keeps its stars", strstr(text, "*tag*") != NULL);
    CHECK("code loses its backticks", !strstr(text, "`code`") && strstr(text, "code"));
    CHECK("the example's marks are gone", !strstr(text, ">\n") && !strstr(text, "\n<"));
    CHECK("the example is coloured", strstr(text, HELP_SGR_EXAMPLE "    :help") != NULL);
    buffer_free(&b);

    Buffer plain = {0};
    help_text(&plain, false);
    buffer_append_byte(&plain, 0);
    s64 at = help_tag_line_offset((const char *)plain.p, "'leader'");
    CHECK("a tag's line is found", at >= 0 && strstr((const char *)plain.p + at, "*'leader'*") != NULL);
    buffer_free(&plain);
}

// words in capitals are the bar's, for the mode, and nothing else's (a key in <>, one letter and a name such as URL
// aren't words)
static void check_quiet(const char *text)
{
    static const char *const names[] = {"URL", "ID", "OSC", "CLI"};
    for (const char *s = text; s && *s;)
    {
        u64 size = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        bool word = size > 1 && !isalpha((u8)s[size]) && (s == text || (!isalpha((u8)s[-1]) && s[-1] != '<'));
        for (u64 i = 0; i < array_count(names); i++)
        {
            word = word && (strlen(names[i]) != size || strncmp(s, names[i], size));
        }
        if (word)
        {
            printf("FAIL a word in capitals: %s\n", text);
            failures++;
            return;
        }
        s += MAX(size, 1);
    }
}

s32 main(void)
{
    help_load();
    CHECK("the help has tags", help_state.tag_count > 100);
    check_tags_unique();
    for (u64 i = 0; i < array_count(help_pages); i++)
    {
        char tag[64];
        copy_text(tag, sizeof tag, help_pages[i].name);
        expect_tag("a page", tag);
        check_links(help_pages[i].name, help_pages[i].text);
    }
    check_links("index.txt", help_state.index_text);

    for (u64 i = 0; i < array_count(commands); i++)
    {
        char tag[64];
        snprintf(tag, sizeof tag, ":%s", commands[i].name);
        expect_tag("a command", tag);
    }
    for (u64 i = 0; i < array_count(options); i++)
    {
        char tag[64];
        snprintf(tag, sizeof tag, "'%s'", options[i].name);
        expect_tag("an option", tag);
    }
    for (u64 i = 0; i < array_count(actions); i++)
    {
        expect_tag("an action", actions[i].name);
    }
    for (u64 i = 0; i < array_count(keymap_defaults); i++)
    { // (a default key runs a command: it has its help)
        const char *command = keymap_defaults[i].command;
        char tag[64];
        snprintf(tag, sizeof tag, ":%.*s", command ? (s32)strcspn(command, " ") : 0, command ? command : "");
        expect_tag("a default key's command", tag);
    }
    for (s32 i = 0; i < NCMDS; i++)
    {
        char tag[64];
        snprintf(tag, sizeof tag, "normal-%s", normal_commands[i].name);
        expect_tag("a NORMAL command", tag);
    }
    for (u64 i = 0; i < array_count(normal_defaults); i++)
    {
        check_normal_key(normal_defaults[i].modes, normal_defaults[i].lhs);
    }
    for (u64 i = 0; i < array_count(commands); i++)
    {
        check_quiet(commands[i].help);
    }
    for (s32 i = 0; i < NCMDS; i++)
    {
        check_quiet(normal_commands[i].desc);
    }
    for (u64 i = 0; i < array_count(keymap_defaults); i++)
    {
        check_quiet(keymap_defaults[i].desc);
    }
    check_lua_module();
    check_lookup();
    check_rendering();

    if (failures)
    {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("help: all passed\n");
    return 0;
}
