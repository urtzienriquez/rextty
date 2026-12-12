

// the shifted characters of a US keyboard, and the keys that type them
static const char key_spelling_shifted[] = "~!@#$%^&*()_+{}|:\"<>?";
static const char key_spelling_unshifted[] = "`1234567890-=[]\\;',./";

static Key key_spelling_normalize(Key k)
{
    if (k.cp >= 'A' && k.cp <= 'Z')
    {
        return (Key){k.cp - 'A' + 'a', k.mods | MOD_SHIFT};
    }
    if (k.cp > 0 && k.cp < 128)
    {
        const char *p = strchr(key_spelling_shifted, k.cp);
        if (p)
        {
            return (Key){key_spelling_unshifted[p - key_spelling_shifted], k.mods | MOD_SHIFT};
        }
    }
    return k;
}

static Key key_spelling_denormalize(Key k)
{
    if (!(k.mods & MOD_SHIFT))
    {
        return k;
    }
    if (k.cp >= 'a' && k.cp <= 'z')
    {
        return (Key){k.cp - 'a' + 'A', k.mods & ~MOD_SHIFT};
    }
    if (k.cp > 0 && k.cp < 128)
    {
        const char *p = strchr(key_spelling_unshifted, k.cp);
        if (p)
        {
            return (Key){key_spelling_shifted[p - key_spelling_unshifted], k.mods & ~MOD_SHIFT};
        }
    }
    return k;
}

static const struct
{
    const char *name; // Rex's spelling
    s32 cp;
    const char *code; // the physical key, for client.key
} key_spelling_named[] = {
    {"left", KEY_LEFT, "arrow_left"},
    {"right", KEY_RIGHT, "arrow_right"},
    {"up", KEY_UP, "arrow_up"},
    {"down", KEY_DOWN, "arrow_down"},
    {"home", KEY_HOME, "home"},
    {"end", KEY_END, "end"},
    {"pageup", KEY_PAGEUP, "page_up"},
    {"pagedown", KEY_PAGEDOWN, "page_down"},
    {"insert", KEY_INSERT, "insert"},
    {"delete", KEY_DELETE, "delete"},
    {"space", KEY_SPACE, "space"},
    {"enter", KEY_ENTER, "enter"},
    {"esc", KEY_ESC, "escape"},
    {"tab", KEY_TAB, "tab"},
    {"backspace", KEY_BACKSPACE, "backspace"},
};

// other spellings Rex accepts for the same keys
static const struct
{
    const char *alias, *name;
} key_spelling_aliases[] = {
    {"arrow_left", "left"}, {"arrow_right", "right"},  {"arrow_up", "up"},  {"arrow_down", "down"},
    {"page_up", "pageup"},  {"page_down", "pagedown"}, {"escape", "esc"},   {"return", "enter"},
    {"del", "delete"},      {"ins", "insert"},         {"bs", "backspace"},
};

static const struct
{
    char ch;
    const char *code;
} key_spelling_punctuation[] = {
    {'`', "backquote"},     {'-', "minus"},      {'=', "equal"},     {'[', "bracket_left"},
    {']', "bracket_right"}, {'\\', "backslash"}, {';', "semicolon"}, {'\'', "quote"},
    {',', "comma"},         {'.', "period"},     {'/', "slash"},
};

static s32 key_spelling_named_codepoint(const char *s)
{
    for (u64 i = 0; i < array_count(key_spelling_aliases); i++)
    {
        if (!strcasecmp(s, key_spelling_aliases[i].alias))
        {
            s = key_spelling_aliases[i].name;
        }
    }
    for (u64 i = 0; i < array_count(key_spelling_named); i++)
    {
        if (!strcasecmp(s, key_spelling_named[i].name))
        {
            return key_spelling_named[i].cp;
        }
    }
    if ((s[0] == 'f' || s[0] == 'F') && s[1] >= '1' && s[1] <= '9')
    {
        s32 n = atoi(s + 1);
        if (n >= 1 && n <= 12)
        {
            return KEY_F1 + n - 1;
        }
    }
    return -1;
}

// a physical key written [KeyK], [Digit5], [Space], ...
static s32 key_spelling_physical_codepoint(const char *s)
{
    u64 n = strlen(s);
    if (n < 3 || s[n - 1] != ']')
    {
        return -1;
    }
    char code[32];
    snprintf(code, sizeof code, "%.*s", (s32)(n - 2), s + 1);
    if (!strncmp(code, "Key", 3) && code[3] && !code[4])
    {
        return code[3] >= 'A' && code[3] <= 'Z' ? code[3] - 'A' + 'a' : -1;
    }
    if (!strncmp(code, "Digit", 5) && code[5] >= '0' && code[5] <= '9' && !code[6])
    {
        return code[5];
    }
    static const struct
    {
        const char *code;
        s32 cp;
    } w3c[] = {{"Space", KEY_SPACE},
               {"Enter", KEY_ENTER},
               {"Escape", KEY_ESC},
               {"Tab", KEY_TAB},
               {"Backspace", KEY_BACKSPACE},
               {"Backquote", '`'},
               {"Minus", '-'},
               {"Equal", '='},
               {"BracketLeft", '['},
               {"BracketRight", ']'},
               {"Backslash", '\\'},
               {"Semicolon", ';'},
               {"Quote", '\''},
               {"Comma", ','},
               {"Period", '.'},
               {"Slash", '/'},
               {"ArrowLeft", KEY_LEFT},
               {"ArrowRight", KEY_RIGHT},
               {"ArrowUp", KEY_UP},
               {"ArrowDown", KEY_DOWN}};
    for (u64 i = 0; i < array_count(w3c); i++)
    {
        if (!strcmp(code, w3c[i].code))
        {
            return w3c[i].cp;
        }
    }
    return key_spelling_named_codepoint(code);
}

static bool key_spelling_parse(const char *s, Key *out)
{
    s32 mods = 0;
    const char *p = s;
    for (;;)
    {
        const char *plus = strchr(p, '+');
        if (!plus || plus == p)
        {
            break; // (a key of its own can't be "+": Rex can't read it either)
        }
        u64 len = (u64)(plus - p);
        char mod[16];
        if (len >= sizeof mod)
        {
            return false;
        }
        memcpy(mod, p, len);
        mod[len] = 0;
        if (!strcasecmp(mod, "ctrl") || !strcasecmp(mod, "control"))
        {
            mods |= MOD_CTRL;
        }
        else if (!strcasecmp(mod, "alt") || !strcasecmp(mod, "opt") || !strcasecmp(mod, "option"))
        {
            mods |= MOD_ALT;
        }
        else if (!strcasecmp(mod, "shift"))
        {
            mods |= MOD_SHIFT;
        }
        else if (!strcasecmp(mod, "cmd") || !strcasecmp(mod, "super") || !strcasecmp(mod, "meta") ||
                 !strcasecmp(mod, "command"))
        {
            mods |= MOD_SUPER;
        }
        else
        {
            return false;
        }
        p = plus + 1;
    }
    if (!*p)
    {
        return false;
    }
    s32 cp;
    if (p[0] == '[' && p[1])
    {
        cp = key_spelling_physical_codepoint(p); // ([KeyK]; "[" alone is the key)
    }
    else if (!p[1])
    {
        cp = (u8)p[0] < 128 ? (u8)p[0] : -1;
    }
    else
    {
        cp = key_spelling_named_codepoint(p);
    }
    if (cp < 0)
    {
        return false;
    }
    if (cp >= 'A' && cp <= 'Z')
    {
        cp += 'a' - 'A'; // (Rex: alt+H is alt+h)
    }
    *out = key_spelling_normalize((Key){cp, mods});
    return true;
}

static void key_spelling_name(Key k, char *buf, u64 n)
{
    char base[16] = "";
    for (u64 i = 0; i < array_count(key_spelling_named); i++)
    {
        if (key_spelling_named[i].cp == k.cp)
        {
            snprintf(base, sizeof base, "%s", key_spelling_named[i].name);
        }
    }
    if (!base[0])
    {
        if (k.cp >= KEY_F1 && k.cp < KEY_F1 + 12)
        {
            snprintf(base, sizeof base, "f%d", k.cp - KEY_F1 + 1);
        }
        else if (k.cp > 32 && k.cp < 127)
        {
            snprintf(base, sizeof base, "%c", k.cp);
        }
        else
        {
            snprintf(base, sizeof base, "?");
        }
    }
    snprintf(buf, n, "%s%s%s%s%s", k.mods & MOD_CTRL ? "ctrl+" : "", k.mods & MOD_ALT ? "alt+" : "",
             k.mods & MOD_SHIFT ? "shift+" : "", k.mods & MOD_SUPER ? "cmd+" : "", base);
}

static bool key_spelling_from_any(const char *s, char *buf, u64 n)
{
    Key k;
    if (s[0] == '<' && s[1])
    { // Neovim notation
        if (!key_parse(s, &k))
        {
            return false;
        }
    }
    else if (s[0] && !s[1])
    { // one character
        k = (Key){(u8)s[0], 0};
        if (k.cp >= 128)
        {
            return false;
        }
    }
    else if (!key_spelling_parse(s, &k))
    {
        return false;
    }
    key_spelling_name(key_spelling_normalize(k), buf, n);
    u64 length = strlen(buf);
    if (length && buf[length - 1] == '?' && (length == 1 || buf[length - 2] == '+'))
    { // (a key Rex has no name for: "?" would be shift+/, another key)
        fail("no name for that key");
        return false;
    }
    return true;
}

static void key_spelling_event_json(Buffer *b, Key k, const char *action)
{
    k = key_spelling_normalize(k);
    const char *code = "unidentified";
    char letter[16];
    if (k.cp >= 'a' && k.cp <= 'z')
    {
        snprintf(letter, sizeof letter, "key_%c", k.cp);
        code = letter;
    }
    else if (k.cp >= '0' && k.cp <= '9')
    {
        snprintf(letter, sizeof letter, "digit_%c", k.cp);
        code = letter;
    }
    else if (k.cp >= KEY_F1 && k.cp < KEY_F1 + 12)
    {
        snprintf(letter, sizeof letter, "f%d", k.cp - KEY_F1 + 1);
        code = letter;
    }
    else
    {
        for (u64 i = 0; i < array_count(key_spelling_punctuation); i++)
        {
            if (key_spelling_punctuation[i].ch == k.cp)
            {
                code = key_spelling_punctuation[i].code;
            }
        }
        for (u64 i = 0; i < array_count(key_spelling_named); i++)
        {
            if (key_spelling_named[i].cp == k.cp)
            {
                code = key_spelling_named[i].code;
            }
        }
    }
    char mods[48];
    snprintf(mods, sizeof mods, "%s%s%s%s", k.mods & MOD_SHIFT ? "+shift" : "", k.mods & MOD_CTRL ? "+ctrl" : "",
             k.mods & MOD_ALT ? "+alt" : "", k.mods & MOD_SUPER ? "+super" : "");
    // the text it types (only without ctrl, alt or super)
    char text[4] = "";
    bool printable = (k.cp > 32 && k.cp < 127) || k.cp == KEY_SPACE;
    if (printable && !(k.mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)))
    {
        s32 c = k.cp;
        if (k.mods & MOD_SHIFT)
        {
            if (c >= 'a' && c <= 'z')
            {
                c -= 'a' - 'A';
            }
            else
            {
                const char *p = strchr(key_spelling_unshifted, c);
                if (p)
                {
                    c = key_spelling_shifted[p - key_spelling_unshifted];
                }
            }
        }
        text[0] = (char)c;
    }
    buffer_append_text(b, "{\"key\":");
    json_quote_str(b, code);
    buffer_append_text(b, ",\"mods\":");
    json_quote_str(b, mods[0] ? mods + 1 : "");
    buffer_printf(b, ",\"consumed_mods\":\"%s\",\"text\":", text[0] && (k.mods & MOD_SHIFT) ? "shift" : "");
    json_quote_str(b, text);
    buffer_printf(b, ",\"unshifted_codepoint\":%d,\"composing\":false,\"action\":\"%s\"}", printable ? k.cp : 0,
                  action);
}
