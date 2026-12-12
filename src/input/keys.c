// Keys: decoding what the host terminal sends (legacy bytes or the kitty keyboard protocol), and Neovim-style key
// notation ("<C-M-h>").

static Key key_make(s32 cp, s32 mods)
{
    // letters are lowercase, with shift as a modifier
    if (cp >= 'A' && cp <= 'Z')
    {
        cp += 'a' - 'A';
        mods |= MOD_SHIFT;
    }
    return (Key){cp, mods};
}

// a single byte as a key (control characters are ctrl+letter)
static Key key_from_byte(u8 c)
{
    switch (c)
    {
        case 0:
            return (Key){' ', MOD_CTRL};
        case 9:
            return (Key){KEY_TAB, 0};
        case 10:
        case 13:
            return (Key){KEY_ENTER, 0};
        case 27:
            return (Key){KEY_ESC, 0};
        case 127:
            return (Key){KEY_BACKSPACE, 0};
    }
    if (c < 27)
    {
        return (Key){'a' + c - 1, MOD_CTRL};
    }
    if (c < 32)
    {
        return (Key){"\\]^_"[c - 28], MOD_CTRL};
    }
    return key_make(c, 0);
}

static s32 key_csi_tilde(s32 n)
{
    switch (n)
    {
        case 1:
        case 7:
            return KEY_HOME;
        case 2:
            return KEY_INSERT;
        case 3:
            return KEY_DELETE;
        case 4:
        case 8:
            return KEY_END;
        case 5:
            return KEY_PAGEUP;
        case 6:
            return KEY_PAGEDOWN;
        case 11:
        case 12:
        case 13:
        case 14:
            return KEY_F1 + n - 11;
        case 15:
            return KEY_F1 + 4;
        case 17:
        case 18:
        case 19:
        case 20:
        case 21:
            return KEY_F1 + 5 + n - 17;
        case 23:
        case 24:
            return KEY_F1 + 10 + n - 23;
    }
    return -1;
}

// kitty functional key codes (CSI code u)
static s32 key_kitty(s32 code)
{
    switch (code)
    {
        case 57399 ... 57408:
            return '0' + code - 57399; // keypad digits
        case 57414:
            return KEY_ENTER;
        case 57417:
            return KEY_LEFT;
        case 57418:
            return KEY_RIGHT;
        case 57419:
            return KEY_UP;
        case 57420:
            return KEY_DOWN;
        case 57421:
            return KEY_PAGEUP;
        case 57422:
            return KEY_PAGEDOWN;
        case 57423:
            return KEY_HOME;
        case 57424:
            return KEY_END;
        case 57425:
            return KEY_INSERT;
        case 57426:
            return KEY_DELETE;
        case 57364 ... 57375:
            return KEY_F1 + 12 + code - 57364; // F13+ (unnamed)
    }
    return code;
}

// parameters "a:b:c;d:e" into up to 3 groups of 3 numbers (-1: absent)
static void key_csi_params(const u8 *p, u64 n, s32 out[3][3])
{
    for (s32 i = 0; i < 3; i++)
    {
        for (s32 j = 0; j < 3; j++)
        {
            out[i][j] = -1;
        }
    }
    s32 g = 0, s = 0;
    for (u64 i = 0; i < n && g < 3; i++)
    {
        u8 c = p[i];
        if (c >= '0' && c <= '9')
        {
            if (out[g][s] < 0)
            {
                out[g][s] = 0;
            }
            if (out[g][s] < 10000000)
            {
                out[g][s] = out[g][s] * 10 + (c - '0');
            }
        }
        else if (c == ':')
        {
            if (s < 2)
            {
                s++;
            }
        }
        else if (c == ';')
        {
            g++;
            s = 0;
        }
    }
}

static inline u64 key_next(const u8 *p, u64 n, InputKind *kind, Key *key, Mouse *mouse)
{
    *kind = IN_KEY;
    *key = (Key){-1, 0};
    if (p[0] != 0x1b)
    {
        if (p[0] < 0x20 || p[0] == 0x7f)
        {
            *key = key_from_byte(p[0]);
            return 1;
        }
        s32 len;
        s32 cp = utf8_decode(p, n, &len);
        if (cp < 0)
        {
            *kind = IN_INCOMPLETE;
            return 0;
        }
        *key = key_make(cp, 0);
        return (u64)len;
    }
    if (n == 1)
    { // a lone escape
        *key = (Key){KEY_ESC, 0};
        return 1;
    }
    if (p[1] == '[' || p[1] == 'O')
    {
        u64 i = 2;
        while (i < n && (p[i] < 0x40 || p[i] > 0x7e))
        {
            i++;
        }
        if (i >= n)
        {
            *kind = IN_INCOMPLETE;
            return 0;
        }
        u64 len = i + 1;
        u8 fin = p[i];
        if (p[1] == 'O')
        { // SS3: arrows, F1-F4 (application mode)
            s32 mods = 0;
            if (len > 3)
            {
                s32 pr[3][3];
                key_csi_params(p + 2, i - 2, pr);
                if (pr[0][0] > 0)
                {
                    mods = (pr[0][0] - 1) & 0x0F; // (not caps or num lock)
                }
            }
            switch (fin)
            {
                case 'A':
                    *key = (Key){KEY_UP, mods};
                    break;
                case 'B':
                    *key = (Key){KEY_DOWN, mods};
                    break;
                case 'C':
                    *key = (Key){KEY_RIGHT, mods};
                    break;
                case 'D':
                    *key = (Key){KEY_LEFT, mods};
                    break;
                case 'H':
                    *key = (Key){KEY_HOME, mods};
                    break;
                case 'F':
                    *key = (Key){KEY_END, mods};
                    break;
                case 'P':
                case 'Q':
                case 'R':
                case 'S':
                    *key = (Key){KEY_F1 + fin - 'P', mods};
                    break;
                case 'M':
                    *key = (Key){KEY_ENTER, mods};
                    break;
                default:
                    *kind = IN_OTHER;
            }
            return len;
        }
        if (p[2] == '<' && (fin == 'M' || fin == 'm'))
        { // SGR mouse
            s32 pr[3][3];
            key_csi_params(p + 3, i - 3, pr);
            *kind = IN_MOUSE;
            mouse->no_forward = false;
            mouse->button = MAX(pr[0][0], 0);
            mouse->x = MAX(pr[1][0], 1) - 1;
            mouse->y = MAX(pr[2][0], 1) - 1;
            mouse->release = fin == 'm';
            return len;
        }
        if (len == 6 && !memcmp(p, "\x1b[200~", 6))
        {
            *kind = IN_PASTE;
            return len;
        }
        if (p[2] == '?' || p[2] == '>' || p[2] == '=' || p[2] == '<')
        { // replies
            *kind = IN_OTHER;
            return len;
        }
        s32 pr[3][3];
        key_csi_params(p + 2, i - 2, pr);
        s32 mods = pr[1][0] > 0 ? (pr[1][0] - 1) & 0x0F : 0; // (shift, alt, ctrl, super: not caps or num lock)
        switch (fin)
        {
            case 'u': { // kitty: code[:shifted[:base]] ; mods[:event] ; text
                s32 code = pr[0][0], shifted = pr[0][1];
                if (pr[1][1] == 3)
                {
                    *kind = IN_RELEASE;
                }
                if (code < 0 || code > 0x10FFFF)
                { // (past Unicode: not a key we'd confuse with ours)
                    *kind = IN_OTHER;
                    return len;
                }
                if (shifted > 0x10FFFF)
                {
                    shifted = -1;
                }
                s32 cp = key_kitty(code);
                if ((mods & MOD_SHIFT) && shifted > 0 && !(shifted >= 'A' && shifted <= 'Z'))
                {
                    cp = shifted; // shift+5 is %
                    mods &= ~MOD_SHIFT;
                }
                if (cp >= 57441 && cp <= 57452)
                {
                    *kind = *kind == IN_RELEASE ? IN_RELEASE : IN_OTHER; // a modifier alone
                }
                *key = key_make(cp, mods & 0x0F);
                if (*kind == IN_OTHER)
                {
                    *key = (Key){-1, 0};
                }
                return len;
            }
            case 'A':
                *key = (Key){KEY_UP, mods};
                break;
            case 'B':
                *key = (Key){KEY_DOWN, mods};
                break;
            case 'C':
                *key = (Key){KEY_RIGHT, mods};
                break;
            case 'D':
                *key = (Key){KEY_LEFT, mods};
                break;
            case 'H':
                *key = (Key){KEY_HOME, mods};
                break;
            case 'F':
                *key = (Key){KEY_END, mods};
                break;
            case 'P':
            case 'Q':
            case 'S':
                *key = (Key){KEY_F1 + fin - 'P', mods};
                break;
            case 'Z':
                *key = (Key){KEY_TAB, MOD_SHIFT};
                break;
            case '~': {
                s32 k = key_csi_tilde(pr[0][0]);
                if (k < 0)
                {
                    *kind = IN_OTHER;
                }
                else
                {
                    *key = (Key){k, mods};
                }
                break;
            }
            default:
                *kind = IN_OTHER; // (focus in/out, reports)
        }
        if (pr[1][1] == 3 && *kind == IN_KEY)
        {
            *kind = IN_RELEASE;
        }
        return len;
    }
    if (p[1] == 0x1b)
    { // alt+escape
        *key = (Key){KEY_ESC, MOD_ALT};
        return 2;
    }
    if (p[1] == ']' || p[1] == 'P' || p[1] == '_')
    { // OSC / DCS / APC replies: to ST or BEL
        for (u64 i = 2; i < n; i++)
        {
            if (p[i] == 0x07)
            {
                *kind = IN_OTHER;
                return i + 1;
            }
            if (p[i] == 0x1b && i + 1 < n && p[i + 1] == '\\')
            {
                *kind = IN_OTHER;
                return i + 2;
            }
        }
        *kind = IN_INCOMPLETE;
        return 0;
    }
    // alt+key
    s32 len;
    s32 cp = p[1] < 0x20 || p[1] == 0x7f ? -2 : utf8_decode(p + 1, n - 1, &len);
    if (cp == -2)
    {
        *key = key_from_byte(p[1]);
        key->mods |= MOD_ALT;
        return 2;
    }
    if (cp < 0)
    {
        *kind = IN_INCOMPLETE;
        return 0;
    }
    *key = key_make(cp, MOD_ALT);
    return 1 + (u64)len;
}

static const struct
{
    const char *name;
    s32 cp;
} key_names[] = {
    {"CR", KEY_ENTER},      {"Enter", KEY_ENTER},   {"Return", KEY_ENTER},
    {"Tab", KEY_TAB},       {"Esc", KEY_ESC},       {"BS", KEY_BACKSPACE},
    {"Space", ' '},         {"Up", KEY_UP},         {"Down", KEY_DOWN},
    {"Left", KEY_LEFT},     {"Right", KEY_RIGHT},   {"Home", KEY_HOME},
    {"End", KEY_END},       {"PageUp", KEY_PAGEUP}, {"PageDown", KEY_PAGEDOWN},
    {"Insert", KEY_INSERT}, {"Del", KEY_DELETE},    {"lt", '<'},
    {"Bar", '|'},           {"Bslash", '\\'},
};

static bool key_parse(const char *s, Key *out)
{
    u64 n = strlen(s);
    if (!n)
    {
        return false;
    }
    if (s[0] != '<' || n < 3 || s[n - 1] != '>')
    { // a single character
        s32 len;
        s32 cp = utf8_decode((const u8 *)s, n, &len);
        if (cp < 0 || (u64)len != n)
        {
            return false;
        }
        *out = key_make(cp, 0);
        return true;
    }
    char buf[64];
    if (n - 2 >= sizeof buf)
    {
        return false;
    }
    memcpy(buf, s + 1, n - 2);
    buf[n - 2] = 0;
    s32 mods = 0;
    char *k = buf;
    // modifiers: C- M- A- S- D- (the key itself may be "-")
    while (k[0] && k[1] == '-' && k[2])
    {
        switch (k[0])
        {
            case 'C':
            case 'c':
                mods |= MOD_CTRL;
                break;
            case 'M':
            case 'm':
            case 'A':
            case 'a':
                mods |= MOD_ALT;
                break;
            case 'S':
            case 's':
                mods |= MOD_SHIFT;
                break;
            case 'D':
            case 'd':
                mods |= MOD_SUPER;
                break;
            default:
                return false;
        }
        k += 2;
    }
    for (u64 i = 0; i < array_count(key_names); i++)
    {
        if (!strcasecmp(k, key_names[i].name))
        {
            *out = key_make(key_names[i].cp, mods);
            return true;
        }
    }
    if ((k[0] == 'F' || k[0] == 'f') && k[1] >= '1' && k[1] <= '9')
    {
        s32 f = 0;
        if (sscanf(k + 1, "%d", &f) == 1 && f >= 1 && f <= 12)
        {
            *out = (Key){KEY_F1 + f - 1, mods};
            return true;
        }
    }
    s32 len;
    s32 cp = utf8_decode((const u8 *)k, strlen(k), &len);
    if (cp < 0 || (u64)len != strlen(k))
    {
        return false;
    }
    *out = key_make(cp, mods);
    return true;
}

static void key_name(Key k, char *buf, u64 n)
{
    const char *name = NULL;
    for (u64 i = 0; i < array_count(key_names); i++)
    {
        if (key_names[i].cp == k.cp && k.cp != '<' && k.cp != '|' && k.cp != '\\')
        {
            name = key_names[i].name;
            break;
        }
    }
    char ch[16] = "";
    s32 mods = k.mods;
    if (!name)
    {
        if (k.cp >= KEY_F1 && k.cp < KEY_F1 + 24)
        {
            snprintf(ch, sizeof ch, "F%d", k.cp - KEY_F1 + 1);
        }
        else if (k.cp >= 'a' && k.cp <= 'z' && (mods & MOD_SHIFT))
        {
            ch[0] = (char)(k.cp - 'a' + 'A');
            mods &= ~MOD_SHIFT;
        }
        else if (k.cp > 0 && k.cp < 0x110000)
        {
            ch[utf8_encode((u32)k.cp, ch)] = 0;
        }
        else
        {
            snprintf(ch, sizeof ch, "?");
        }
        name = ch;
    }
    bool single = name == ch && ch[0] && !(k.cp >= KEY_F1 && k.cp < KEY_F1 + 24); // one character
    if (!mods && single)
    {
        snprintf(buf, n, "%s", name);
        return;
    }
    snprintf(buf, n, "<%s%s%s%s%s>", mods & MOD_CTRL ? "C-" : "", mods & MOD_ALT ? "M-" : "",
             mods & MOD_SHIFT ? "S-" : "", mods & MOD_SUPER ? "D-" : "", name);
}

static inline u64 key_legacy(Key k, u8 *out, u64 cap)
{
    s32 cp = k.cp, m = k.mods;
    if (cap < 8 || cp < 0 || (m & MOD_SUPER))
    {
        return 0;
    }
    u64 n = 0;
    if (m & MOD_ALT)
    {
        out[n++] = 0x1b;
    }
    switch (cp)
    {
        case KEY_ESC:
            out[n++] = 0x1b;
            return n;
        case KEY_ENTER:
            out[n++] = '\r';
            return n;
        case KEY_BACKSPACE:
            out[n++] = m & MOD_CTRL ? 0x08 : 0x7f;
            return n;
        case KEY_TAB:
            if (m & MOD_SHIFT)
            {
                memcpy(out + n, "\x1b[Z", 3);
                return n + 3;
            }
            out[n++] = '\t';
            return n;
    }
    if (cp >= 0x110000)
    {
        return 0; // (arrows and the like come in their legacy form already)
    }
    if (cp >= 'a' && cp <= 'z' && (m & MOD_SHIFT))
    {
        cp -= 'a' - 'A';
    }
    if (m & MOD_CTRL)
    {
        s32 c = cp >= 'a' && cp <= 'z' ? cp - 'a' + 'A' : cp;
        if (c >= '@' && c <= '_')
        {
            out[n++] = (u8)(c - '@');
        }
        else if (c == ' ' || c == '2')
        {
            out[n++] = 0;
        }
        else if (c >= '3' && c <= '7')
        {
            out[n++] = (u8)(c - '3' + 27);
        }
        else if (c == '8' || c == '?')
        {
            out[n++] = 0x7f;
        }
        else if (c == '/')
        {
            out[n++] = 0x1f;
        }
        else
        {
            goto text;
        }
        return n;
    }
text:
    n += (u64)utf8_encode((u32)cp, (char *)out + n); // (cap is 8 or more: room for ESC and 4 bytes)
    return n;
}
