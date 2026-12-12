// Messages: a small card in the top-right corner, gone after a while.

static bool toast_shown;

static bool toast_wanted(void)
{
    return app.message[0] && time_now_ms() < app.message_until;
}

// the message in lines of at most w columns, broken between words; how many
#define TOAST_LINES 10
static s32 toast_wrap(const char *msg, s32 w, char lines[][sizeof app.message], s32 max)
{
    s32 n = 0;
    const char *p = msg;
    while (*p == ' ')
    {
        p++;
    }
    while (*p && n < max)
    {
        const char *start = p, *brk = NULL;
        s32 cols = 0;
        while (*p)
        {
            s32 size = utf8_len((u8)*p);
            if ((s32)strnlen(p, (u64)size) < size)
            {
                p += strlen(p); // (a character cut off at the end: dropped)
                break;
            }
            s32 columns = screen_char_columns(p);
            if (cols + columns > w)
            {
                break;
            }
            if (*p == ' ')
            {
                brk = p;
            }
            p += size;
            cols += columns;
        }
        if (*p && *p != ' ' && brk && n < max - 1)
        {
            p = brk; // (between words, if a word fits)
        }
        u64 len = (u64)(p - start);
        if (*p && n == max - 1)
        { // (the last line that fits: an ellipsis)
            while (len && cols >= w)
            { // (a whole character at a time)
                do
                {
                    len--;
                } while (len && ((u8)start[len] & 0xC0) == 0x80);
                cols -= screen_char_columns(start + len);
            }
            snprintf(lines[n], sizeof lines[n], "%.*s…", (s32)len, start);
        }
        else
        {
            snprintf(lines[n], sizeof lines[n], "%.*s", (s32)len, start);
        }
        n++;
        while (*p == ' ')
        {
            p++;
        }
    }
    return n;
}

// A message's heading, split off its text: the program of an agent's notice ("claude · needs permission"), or the
// command or file an error is about ("open: …", "init.lua: …"): one word, a short one. "": none.
static const char *toast_heading(const char *msg, char *heading, u64 size)
{
    heading[0] = 0;
    const char *dot = strstr(msg, " \u00b7 ");
    if (dot && dot > msg && dot - msg < 40)
    {
        snprintf(heading, size, "%.*s", (s32)(dot - msg), msg);
        return dot + strlen(" \u00b7 ");
    }
    const char *colon = strstr(msg, ": ");
    if (colon && colon > msg && colon - msg <= 24 && !memchr(msg, ' ', (u64)(colon - msg)))
    {
        snprintf(heading, size, "%.*s", (s32)(colon - msg), msg);
        return colon + 2;
    }
    return msg;
}

// A message as a card in the top-right corner: a raised background with an accent bar down its left edge (red for
// an error), an icon and the heading in bold, and the text under it, lined up with the heading.
static void toast_draw(void)
{
    Screen *s = &app.scr;
    const Options *o = &app.opt;
    s32 maxw = MIN(MIN(MAX(s->cols / 3, 28), 44), s->cols - 8); // (text columns: narrow, more lines)
    if (maxw < 4)
    {
        return;
    }
    char heading[64];
    const char *text = toast_heading(app.message, heading, sizeof heading);
    // An agent's notice: a robot, the program's name, then what it says of it on a line of its own, in the theme's
    // colour for it (yellow: it needs you, green: done, red: failed); where and the details under it.
    bool agent = app.message_agent && heading[0];
    u64 word_length = strlen(app.message_agent_word);
    const char *word = "";
    if (agent && word_length && !strncmp(text, app.message_agent_word, word_length))
    {
        word = app.message_agent_word;
        text += word_length;
    }
    char lines[TOAST_LINES][sizeof app.message];
    s32 n = toast_wrap(text, maxw, lines, TOAST_LINES - (heading[0] ? 1 : 0) - (*word ? 1 : 0));
    if (!n && !heading[0])
    {
        return;
    }
    s32 tw = MAX(heading[0] ? MIN(screen_text_columns(heading), maxw) : 0, MIN(screen_text_columns(word), maxw));
    for (s32 i = 0; i < n; i++)
    {
        tw = MAX(tw, screen_text_columns(lines[i]));
    }
    // ▌, a space, the icon and a space, the text, a space; a blank row above and below
    s32 width = 4 + tw + 1, h = (heading[0] ? 1 : 0) + (*word ? 1 : 0) + n + 2;
    s32 x0 = s->cols - width - 1, y0 = app.opt.bar == 1 ? 1 : 0;
    if (x0 < 0 || y0 + h > s->rows)
    {
        return;
    }
    if (app.overlay_count < (s32)array_count(app.overlays))
    {
        app.overlays[app.overlay_count++] = (OverlayBox){x0, y0, width, h};
    }
    // clang-format off
    static const struct
    {
        u64 color; // (its offset in Options)
        const char *icon;
    } looks[] = {
        [MESSAGE_INFO]  = {offsetof(Options, c_border_active), "\uF05A"}, // ()
        [MESSAGE_WARN]  = {offsetof(Options, c_warn),          "\uF071"}, // ()
        [MESSAGE_ERROR] = {offsetof(Options, c_error),         "\uF057"}, // ()
    };
    // clang-format on
    u32 bg = o->c_tab_bg, accent = *(const u32 *)((const char *)o + looks[app.message_level].color);
    u32 agent_color = app.message_agent == ACT_BLOCKED ? COLOR_PALETTE(3)
                      : app.message_agent == ACT_ERROR ? COLOR_PALETTE(1)
                                                       : COLOR_PALETTE(2);
    if (agent)
    {
        accent = agent_color;
    }
    screen_fill(s, x0, y0, width, h, COLOR_DEFAULT, bg);
    for (s32 y = y0; y < y0 + h; y++)
    {
        screen_put(s, x0, y, "\u258c", accent, bg); // (▌)
    }
    s32 y = y0 + 1, tx = x0 + 4;
    const char *icon = agent ? "\U000F06A9" : looks[app.message_level].icon; // (󰚩: an agent's)
    screen_text(s, x0 + 2, y, 1, icon, accent, bg, 0);
    if (heading[0])
    { // (an agent's name in the text's colour: the state below carries the colour)
        screen_text(s, tx, y++, tw, heading, agent ? o->c_message : accent, bg, GHOSTTY_STYLE_FLAG_BOLD);
    }
    if (*word)
    {
        screen_text(s, tx, y++, tw, word, accent, bg, GHOSTTY_STYLE_FLAG_BOLD);
    }
    for (s32 i = 0; i < n; i++)
    {
        screen_text(s, tx, y++, tw, lines[i], o->c_message, bg, 0);
    }
}

static void overlay_draw(const char *status, bool error)
{
    Screen *s = &app.scr;
    const Options *o = &app.opt;
    s32 row = s->rows - 1, w = MIN(screen_text_columns(status), s->cols);
    if (w && app.reconnecting)
    {
        screen_text(s, s->cols - w, row, w, status, o->c_error, o->c_bar_bg, GHOSTTY_STYLE_FLAG_BOLD);
    }
    else if (w)
    {
        screen_text(s, s->cols - w, row, w, status, o->c_mode_text,
                    draw_tint(o->c_bar_bg, draw_bar_tint_color(draw_status_color)), GHOSTTY_STYLE_FLAG_BOLD);
    }
}
