// Drawing the parts around the panes: the tab bar, the borders between panes, and the
// terminal title.

// a pane's name: the one the user gave it (:bufferrename), its program's title, the one rextty gave it, or its
// terminal's own ("shell" if none)
static const char *title_of_block(const char *block_id, char *buf, u64 n)
{
    block_id = view_buffer_of(block_id);
    const char *label = view_block_label(block_id);
    if (label)
    {
        return label;
    }
    const char *t = title_get(block_id);
    if (t && *t)
    {
        return t;
    }
    t = title_own(block_id);
    if (*t)
    {
        return t;
    }
    Pane *p = pane_by_id(block_id);
    GhosttyString s = {0};
    if (p && p->term && ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_TITLE, &s) == GHOSTTY_SUCCESS && s.len)
    {
        snprintf(buf, n, "%.*s", (s32)s.len, (const char *)s.ptr);
        return buf;
    }
    return "shell";
}

static const char *tab_name(const Tab *w, char *buf, u64 n)
{
    if (w->label[0] && strncmp(w->label, "Window ", 7) != 0)
    {
        return w->label;
    }
    return title_of_block(w->focused, buf, n);
}

// a block of this tab (of the session on screen) needs you
static bool tab_needs_attention(const char *window_id)
{
    if (activity_tab_is_unread(window_id))
    {
        return true;
    }
    const Json *layers = json_get(view_tab_json(window_id), "layers");
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        const Json *blocks = json_get(l, "blocks");
        for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
        {
            const Activity *a = activity_get(view_buffer_of(json_get_str(b, "block_id", "")));
            if (a && (a->bell || a->attention))
            {
                return true;
            }
        }
    }
    return false;
}

static bool view_block_visible(const char *block_id)
{
    // (another tab's panes are here too, and one behind a zoom or minimized: at no size)
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *p = app.panes[i];
        if (!p->in_other_tab && p->w > 0 && !strcmp(p->buffer_id, block_id))
        {
            return true;
        }
    }
    return false;
}

static bool app_title_dirty = true;
static void app_title_mark_dirty(void)
{
    app_title_dirty = true;
    app.bar_dirty = true;
}

// a table's cell: s padded with spaces to width columns, or cut (on a character) with "…"
static void draw_text_cell(Buffer *b, const char *s, s32 width)
{
    if (width <= 0)
    {
        return;
    }
    if (!s)
    {
        s = "";
    }
    s32 w = screen_text_columns(s);
    if (w <= width)
    {
        buffer_append_text(b, s);
        for (; w < width; w++)
        {
            buffer_append_byte(b, ' ');
        }
        return;
    }
    const char *p = s;
    for (s32 cols = 0; *p;) // (room for the …)
    {
        s32 n = utf8_len((u8)*p);
        if ((s32)strnlen(p, (u64)n) < n || cols + screen_char_columns(p) > width - 1)
        {
            break;
        }
        cols += screen_char_columns(p);
        p += n;
    }
    buffer_append(b, s, (u64)(p - s));
    buffer_append_text(b, "…");
}

// a, with t of b in it (colors given as RGB; a palette or default color: a as it is)
static u32 color_mix(u32 a, u32 b, f64 t)
{
    if ((a >> 24) != 2 || (b >> 24) != 2)
    {
        return a;
    }
    s32 r = (s32)((a >> 16 & 0xFF) * (1 - t) + (b >> 16 & 0xFF) * t);
    s32 g = (s32)((a >> 8 & 0xFF) * (1 - t) + (b >> 8 & 0xFF) * t);
    s32 bl = (s32)((a & 0xFF) * (1 - t) + (b & 0xFF) * t);
    return COLOR_RGB(r, g, bl);
}

// how light an RGB color is, 0-1 (a palette or default color: as dark)
static f64 color_luma(u32 c)
{
    if ((c >> 24) != 2)
    {
        return 0;
    }
    return (0.2126 * (c >> 16 & 0xFF) + 0.7152 * (c >> 8 & 0xFF) + 0.0722 * (c & 0xFF)) / 255;
}

// the colour the mode tints the bar with, from the mode status's colour: TERMINAL's and VISUAL's (0: none, NORMAL and
// Rex's modes)
static u32 draw_bar_tint_color(u32 status_color)
{
    if (app.mode == MODE_TERMINAL)
    {
        return app.opt.c_mode_terminal;
    }
    return status_color == app.opt.c_mode_visual ? app.opt.c_mode_visual : 0;
}

// a part of the bar (its background, the focused tab's) with the mode's tint in it; mode_color 0: as it is
static u32 draw_tint(u32 base, u32 mode_color)
{
    if (!mode_color)
    {
        return base;
    }
    if (color_luma(base) >= 0.5) // a light bar: a deeper shade of the color, and more of it
    {
        return color_mix(base, color_mix(mode_color, COLOR_RGB(0, 0, 0), 0.2), 0.55);
    }
    return color_mix(base, mode_color, 0.32);
}

// color, moved toward white or black until its lightness is gap apart from another's (a palette or default
// colour: as it is)
static u32 draw_apart(u32 color, u32 from, f64 gap, bool lighter)
{
    if ((color >> 24) != 2 || (from >> 24) != 2)
    {
        return color;
    }
    u32 toward = lighter ? COLOR_RGB(255, 255, 255) : COLOR_RGB(0, 0, 0);
    for (s32 i = 0; i < 20 && fabs(color_luma(color) - color_luma(from)) < gap; i++)
    {
        color = color_mix(color, toward, 0.08);
    }
    return color;
}

// text that reads on a tinted part of the bar: 0.35 apart in lightness, lighter on a dark background
static u32 draw_readable(u32 fg, u32 bg)
{
    return draw_apart(fg, bg, 0.35, color_luma(bg) < 0.5);
}

// text in a pill: its round ends in the pill's colour on the bar's; the columns it took
static s32 draw_pill(Screen *s, s32 x, s32 row, s32 max, const char *text, u32 fg, u32 pill, u32 bar, u16 attrs)
{
    s32 used = screen_text(s, x, row, max, DRAW_PILL_LEFT, pill, bar, 0);
    used += screen_text(s, x + used, row, max - used, text, fg, pill, attrs);
    used += screen_text(s, x + used, row, max - used, DRAW_PILL_RIGHT, pill, bar, 0);
    return used;
}

// the mode's width on the bar: TERMINAL's, the longest of rextty's own, so that switching modes doesn't move what
// follows (a Rex mode's longer name is cut)
#define DRAW_BAR_MODE_COLUMNS 8

// A tab's program's progress (|progress|): the tab fills with the accent's colour as far as the program is, the
// warning's when paused, the error's when it failed. The window fills it in pixels under the text (kept here, beside
// where the tab is) and a pill's round ends here once the fill reaches them; a terminal fills whole cells. Busy without
// saying how far: the window slides a part of the fill across; a terminal tints the tab faintly all along.
static void draw_tab_progress(s32 tab, const char *window_id, s32 x, s32 row, s32 width)
{
    const Activity *a = activity_tab_progress_of(window_id);
    app.tab_progress_state[tab] = a ? a->progress_state : PROGRESS_NONE;
    app.tab_progress[tab] = a ? a->progress : -1;
    if (!a || width <= 0)
    {
        return;
    }
    const Options *o = &app.opt;
    u32 color = a->progress_state == PROGRESS_ERROR   ? o->c_error
                : a->progress_state == PROGRESS_PAUSE ? o->c_warn
                                                      : o->c_match;
    bool busy = a->progress_state == PROGRESS_INDETERMINATE || (a->progress < 0 && a->progress_state != PROGRESS_ERROR);
    bool pixels = frontend_draws_pixels();
    if (busy && pixels)
    {
        return; // (the window's segment slides inside the tab: its ends stay)
    }
    f64 strength = busy ? DRAW_PROGRESS_TINT / 2 : DRAW_PROGRESS_TINT;
    s32 filled = busy || a->progress < 0 ? width : (width * a->progress + 50) / 100;
    for (s32 i = 0; i < width && x + i < app.scr.cols; i++)
    {
        ScreenCell *c = &app.scr.cur[(u64)row * (u64)app.scr.cols + (u64)(x + i)];
        bool left = !strcmp(c->text, DRAW_PILL_LEFT), right = !strcmp(c->text, DRAW_PILL_RIGHT);
        // (in the window: a pill's left end once there is any, its right end when it is full)
        bool tinted = pixels ? (left && filled > 0) || (right && filled >= width) : i < filled;
        if (!tinted)
        {
            continue;
        }
        if (left || right)
        {
            c->fg = color_mix(c->fg, color, strength); // (a round end: its shape is the text's colour)
        }
        else
        {
            c->bg = color_mix(c->bg, color, strength);
        }
    }
}

// clang-format off
// each shown state's colour (an Options field) on the bar and the borders; its mark is activity_state_mark's
static const struct
{
    u64 color;
    bool bold;
} draw_activity_looks[] = {
    [ACT_IDLE]    = {offsetof(Options, c_border), false},
    [ACT_DONE]    = {offsetof(Options, c_ok),     false},
    [ACT_WORKING] = {offsetof(Options, c_match),  false}, // (its mark turns on the bar: draw_working_frames)
    [ACT_ERROR]   = {offsetof(Options, c_error),  false},
    [ACT_BLOCKED] = {offsetof(Options, c_warn),   true},
};
// working's mark as it turns, as Claude Code's own spinner
static const char *const draw_working_frames[] = {"\u2722", "\u2733", "\u2736", "\u273B", "\u273D", "\u273B", "\u2736", "\u2733"};
// clang-format on

static const char *draw_activity_mark(s32 state)
{
    if (state == ACT_WORKING)
    {
        return draw_working_frames[activity_spin_frame() % (s32)array_count(draw_working_frames)];
    }
    return activity_state_mark(state);
}

static u32 draw_activity_color(s32 state)
{
    return *(const u32 *)((const u8 *)&app.opt + draw_activity_looks[state].color);
}

// A state's mark drawn inside other text (a tab's, in its pill): the last cell of columns [x, x + width) that holds
// it takes the state's colour, readable on the cell's background
static void draw_activity_recolor(s32 x, s32 row, s32 width, s32 state)
{
    const char *mark = draw_activity_mark(state);
    for (s32 i = MIN(x + width, app.scr.cols) - 1; i >= x; i--)
    {
        ScreenCell *c = &app.scr.cur[(u64)row * (u64)app.scr.cols + (u64)i];
        if (!strcmp(c->text, mark))
        {
            c->fg = draw_readable(draw_activity_color(state), c->bg);
            c->attrs |= draw_activity_looks[state].bold ? GHOSTTY_STYLE_FLAG_BOLD : 0;
            return;
        }
    }
}

// the mark of the hidden buffer whose agent needs you most, a badge by the session's name (a click goes there): no tab
// shows it. One at work asks nothing of you, and neither do other hidden buffers (:ls lists them). Returns its columns.
static s32 draw_activity_hidden(s32 x, s32 row, u32 bg)
{
    const char *block_id = NULL;
    s32 state = hidden_state(&block_id);
    if (state == ACT_IDLE || state == ACT_WORKING)
    {
        return 0;
    }
    char text[16];
    snprintf(text, sizeof text, " %s ", activity_state_mark(state));
    u32 color = draw_activity_color(state), badge = color_mix(bg, color, 0.22);
    BarSession *drawn = &app.bar_sessions[app.bar_session_count++];
    drawn->x = x;
    drawn->w = screen_text(&app.scr, x, row, app.scr.cols - x, text, draw_readable(color, badge), badge,
                           draw_activity_looks[state].bold ? GHOSTTY_STYLE_FLAG_BOLD : 0);
    copy_text(drawn->session_id, sizeof drawn->session_id, app.session_id);
    copy_text(drawn->block_id, sizeof drawn->block_id, block_id);
    return drawn->w + screen_text(&app.scr, x + drawn->w, row, app.scr.cols - x - drawn->w, " ", color, bg, 0);
}

// The other sessions with agents that need you, after the session's name, waiting ones first: each a badge tinted
// with its state's colour, its name and mark (" work ? ", with how many when more than one: " api ✓2 "), where a click
// goes; the columns they took. When the names don't fit in max, only the marks; past max even so, "+N" for the rest.
// (Working ones elsewhere ask nothing of you: :sessions shows them.)
static s32 draw_activity_sessions(s32 x, s32 row, s32 max, u32 fg, u32 bg)
{
    ActivitySession sessions[array_count(app.bar_sessions)];
    s32 count = activity_sessions(sessions, (s32)array_count(sessions) - app.bar_session_count);
    char badges[array_count(app.bar_sessions)][2][128]; // (with the name, and without)
    s32 named_columns = 0;
    for (s32 i = 0; i < count; i++)
    {
        const ActivitySession *session = &sessions[i];
        char how_many[16] = "";
        if (session->count > 1)
        {
            snprintf(how_many, sizeof how_many, "%d", session->count);
        }
        const char *mark = activity_state_mark(session->state);
        snprintf(badges[i][0], sizeof badges[i][0], " %.*s %s%s ", text_cut(session->label, 20), session->label, mark,
                 how_many);
        snprintf(badges[i][1], sizeof badges[i][1], " %s%s ", mark, how_many);
        named_columns += screen_text_columns(badges[i][0]) + 1;
    }
    s32 form = named_columns <= max ? 0 : 1;
    s32 used = 0;
    for (s32 i = 0; i < count; i++)
    {
        s32 width = screen_text_columns(badges[i][form]) + 1;
        s32 room = i + 1 < count ? max - 4 : max; // (with more to come: room for "+N ")
        if (used + width > room)
        {
            char rest[16];
            snprintf(rest, sizeof rest, "+%d ", count - i);
            used += screen_text(&app.scr, x + used, row, max - used, rest, fg, bg, 0);
            break;
        }
        const ActivitySession *session = &sessions[i];
        u32 color = draw_activity_color(session->state), badge = color_mix(bg, color, 0.22);
        BarSession *drawn = &app.bar_sessions[app.bar_session_count++];
        drawn->x = x + used;
        drawn->w = screen_text(&app.scr, x + used, row, max - used, badges[i][form], draw_readable(color, badge), badge,
                               draw_activity_looks[session->state].bold ? GHOSTTY_STYLE_FLAG_BOLD : 0);
        used += drawn->w;
        used += screen_text(&app.scr, x + used, row, max - used, " ", fg, bg, 0);
        copy_text(drawn->session_id, sizeof drawn->session_id, session->session_id);
        copy_text(drawn->block_id, sizeof drawn->block_id, session->block_id);
    }
    return used;
}

// the bar: the mode, the session, the other sessions' agents and the tabs at the left; the keys of a sequence so far,
// NORMAL's line and rextty.opt.bar_right's text at the right
static void draw_bar(void)
{
    if (!app.opt.bar)
    {
        return;
    }
    Screen *s = &app.scr;
    s32 row = app.opt.bar == 1 ? 0 : s->rows - 1;
    const Options *o = &app.opt;
    ModeStatus status;
    bool shown = mode_status_parts(&status);
    // The tabs take the mode's tint with the bar: the focused one a block in its own shade of it, the others on the
    // bar, quieter than the focused one's text. Tinting pulls the colours together, so the focused tab is kept as far
    // from the bar as on the plain bar (0.08 at least), and the text made to read. NORMAL: the plain bar, with the
    // focused tab a little lifted from it (0.05 apart) and the mode a quiet grey pill.
    u32 tint = draw_bar_tint_color(shown ? status.color : 0);
    u32 bg = draw_tint(o->c_bar_bg, tint), tab_bg = draw_tint(o->c_tab_bg, tint);
    u32 mode_fg = o->c_mode_text, session_fg = o->c_session, tab_fg = o->c_tab_fg, other_tab_fg = o->c_bar_fg;
    if (tint)
    {
        f64 plain_gap = fabs(color_luma(o->c_tab_bg) - color_luma(o->c_bar_bg));
        tab_bg = draw_apart(tab_bg, bg, MAX(plain_gap, 0.08), color_luma(o->c_tab_bg) >= color_luma(o->c_bar_bg));
        mode_fg = draw_readable(mode_fg, bg), session_fg = draw_readable(session_fg, bg);
        tab_fg = draw_readable(tab_fg, tab_bg), other_tab_fg = draw_readable(other_tab_fg, bg);
        if (other_tab_fg == tab_fg)
        {
            other_tab_fg = color_mix(other_tab_fg, bg, 0.35);
        }
    }
    else
    {
        tab_bg = draw_apart(tab_bg, bg, 0.05, color_luma(o->c_tab_bg) >= color_luma(o->c_bar_bg));
        tab_fg = draw_readable(tab_fg, tab_bg);
    }
    screen_fill(s, 0, row, s->cols, 1, o->c_bar_fg, bg);
    app.bar_tab_count = 0;
    ArenaTemp scratch = scratch_begin(NULL);

    // the mode: a pill in its colour (NORMAL: the focused tab's), its name in the middle of a fixed width, so that
    // switching modes doesn't move what follows
    Buffer mode_name = {.arena = scratch.arena};
    draw_text_cell(&mode_name, shown ? status.mode : "", DRAW_BAR_MODE_COLUMNS);
    while (mode_name.len && mode_name.p[mode_name.len - 1] == ' ')
    {
        mode_name.p[--mode_name.len] = 0; // (padded to the width: centred below instead)
    }
    s32 name_columns = screen_text_columns((const char *)mode_name.p),
        before = (DRAW_BAR_MODE_COLUMNS - name_columns) / 2;
    char mode[64];
    snprintf(mode, sizeof mode, " %*s%s%*s ", before, "", (const char *)mode_name.p,
             DRAW_BAR_MODE_COLUMNS - name_columns - before, "");
    // (NORMAL: a quiet pill, a quarter of the text's colour in the bar's: apart from the bar, not loud)
    u32 mode_bg = shown && status.color ? status.color : color_mix(o->c_mode_text, bg, 0.75);
    u32 mode_name_fg = draw_readable(o->c_mode_text, mode_bg);
    s32 x = screen_text(s, 0, row, s->cols, " ", mode_fg, bg, 0);
    x += draw_pill(s, x, row, s->cols - x, mode, mode_name_fg, mode_bg, bg, GHOSTTY_STYLE_FLAG_BOLD);
    char session[160];
    snprintf(session, sizeof session, " %s ", app.session_label);
    x += screen_text(s, x, row, s->cols - x, session, session_fg, bg, GHOSTTY_STYLE_FLAG_BOLD);
    app.bar_session_count = 0;
    if (o->activity_marks)
    { // (a hidden buffer of this session first; a third of the bar at most, 8 columns at least: the tabs keep the rest)
        x += draw_activity_hidden(x, row, bg);
        x += draw_activity_sessions(x, row, MAX(s->cols / 3 - x, 8), other_tab_fg, bg);
    }
    x += screen_text(s, x, row, s->cols - x, " ", session_fg, bg, 0);

    char keys[80] = "", where[48] = "";
    if (shown && status.keys[0])
    {
        snprintf(keys, sizeof keys, " %s ", status.keys);
    }
    if (shown && status.where[0])
    {
        snprintf(where, sizeof where, " %s ", status.where);
    }
    char *custom = o->bar_right_ref ? config_call_string(scratch.arena, o->bar_right_ref, NULL) : NULL;
    s32 keys_columns = screen_text_columns(keys), where_columns = screen_text_columns(where);
    s32 custom_columns = custom ? MIN(screen_text_columns(custom), s->cols / 2) : 0;
    s32 right = MIN(keys_columns + where_columns + custom_columns, MAX(s->cols - x, 0));
    s32 max = s->cols - right - 1;
    for (s32 i = 0; i < app.tab_count && x < max && app.bar_tab_count < (s32)array_count(app.tab_x); i++)
    {
        const Tab tab_copy = app.tabs[i]; // (a copy: tab_title's Lua may change the view, and app.tabs is the view's)
        const Tab *w = &tab_copy;
        char name[160], tab[220];
        char *title = o->tab_title_ref ? config_call_string(scratch.arena, o->tab_title_ref, w->id) : NULL;
        const char *wn = title ? title : tab_name(w, name, sizeof name);
        s32 wl = text_cut(wn, 40);
        char minimized[24] = ""; // (its floating panes that are minimized: easy to forget otherwise)
        s32 minimized_count = view_tab_minimized_count(w->id);
        if (minimized_count)
        {
            snprintf(minimized, sizeof minimized, " " DRAW_ICON_MINIMIZED " %d", minimized_count);
        }
        // what its agents do, the most urgent (activity_marks), in place of the ● of a tab that needs you
        s32 state = o->activity_marks ? activity_tab_state(w->id) : ACT_IDLE;
        const char *attention = state != ACT_IDLE ? draw_activity_mark(state) : tab_needs_attention(w->id) ? "●" : "";
        char marks[80];
        snprintf(marks, sizeof marks, "%s%s%s%s%s", view_tab_zoomed(w->id) ? " " DRAW_ICON_ZOOMED : "", minimized,
                 activity_tab_is_muted(w->id) ? " " DRAW_ICON_MUTED : "", *attention ? " " : "", attention);
        // the focused tab a pill, the others its text on the bar with the number quieter
        bool active = !strcmp(w->id, app.active_tab);
        s32 used = 0;
        if (active)
        {
            snprintf(tab, sizeof tab, "%d %.*s%s", i + o->tab_base_index, wl, wn, marks);
            used = draw_pill(s, x, row, max - x, tab, tab_fg, tab_bg, bg, GHOSTTY_STYLE_FLAG_BOLD);
        }
        else
        {
            char number[16];
            snprintf(number, sizeof number, " %d ", i + o->tab_base_index);
            snprintf(tab, sizeof tab, "%.*s%s ", wl, wn, marks);
            used = screen_text(s, x, row, max - x, number, color_mix(other_tab_fg, bg, 0.4), bg, 0);
            used += screen_text(s, x + used, row, max - x - used, tab, other_tab_fg, bg, 0);
        }
        draw_tab_progress(app.bar_tab_count, w->id, x, row, used);
        if (state != ACT_IDLE)
        {
            draw_activity_recolor(x, row, used, state); // (after the progress: readable on its fill)
        }
        app.tab_x[app.bar_tab_count] = x;
        app.tab_w[app.bar_tab_count++] = used;
        x += used;
        x += screen_text(s, x, row, max - x, " ", other_tab_fg, bg, 0); // (between tabs)
    }
    s32 rx = s->cols - right;
    rx += screen_text(s, rx, row, s->cols - rx, keys, mode_fg, bg, GHOSTTY_STYLE_FLAG_BOLD);
    rx += screen_text(s, rx, row, s->cols - rx, where, other_tab_fg, bg, 0);
    if (custom)
    {
        screen_text(s, rx, row, s->cols - rx, custom, session_fg, bg, 0);
    }
    scratch_end(scratch);
}

enum
{
    DIVIDER_NONE,
    DIVIDER_VERTICAL,
    DIVIDER_HORIZONTAL
};

// what divider of layer z the cell (x, y) is part of
static s32 draw_divider_kind(s32 x, s32 y, s32 z)
{
    for (s32 i = 0; i < app.divider_count; i++)
    {
        const Divider *d = &app.divs[i];
        if (d->z == z &&
            (d->vertical ? x == d->x && y >= d->y && y < d->y + d->len : y == d->y && x >= d->x && x < d->x + d->len))
        {
            return d->vertical ? DIVIDER_VERTICAL : DIVIDER_HORIZONTAL;
        }
    }
    return DIVIDER_NONE;
}

// a border's glyph by the arms it has: 1 up, 2 down, 4 left, 8 right (heavy, then thin)
// clang-format off
static const char *const draw_border_glyphs[2][16] = {
    {" ", "┃", "┃", "┃", "━", "┛", "┓", "┫", "━", "┗", "┏", "┣", "━", "┻", "┳", "╋"},
    {" ", "│", "│", "│", "─", "╯", "╮", "┤", "─", "╰", "╭", "├", "─", "┴", "┬", "┼"},
};
// clang-format on

// The borders between panes, joined where they meet (┣ ┳ ╋): a cell has its own line's two arms, and one toward a
// border of the other direction beside it. The focused pane's outline (its ring: the cells around it) is in the
// active colour and keeps only its own lines, so it reads as a box: a straight line past a join, its corners
// rounded (only an outline turns a corner: the thin table's two-arm glyphs are round).
// A pane out of the focus whose agent waits for you, is done or failed (activity_marks) has its outline in that
// state's colour, the same way: you see it beside the pane you're on. Where outlines meet, the most urgent one's is
// drawn, and the focused pane's after them: two panes side by side share their one border, and the focused pane is
// told apart by its cursor and the others' fading, while the one that needs you has nothing else.
// (x, y) is one of the cells around pane f, on layer z
static bool draw_on_ring(const Pane *f, s32 z, s32 x, s32 y)
{
    return f && f->z == z && x >= f->x - 1 && x <= f->x + f->w && y >= f->y - 1 && y <= f->y + f->h;
}

// the state a pane's outline shows: one that asks something of you, out of the focus (ACT_IDLE: none)
static s32 draw_outline_state(const Pane *p)
{
    const Activity *a = app.opt.activity_marks ? activity_get(p->buffer_id) : NULL;
    s32 state = a ? activity_shown_state(a) : ACT_IDLE;
    return activity_needs_you(state) && strcmp(p->buffer_id, app.focused_buffer) != 0 ? state : ACT_IDLE;
}

static void draw_dividers(s32 z)
{
    Pane *f = pane_focused();
    bool thin = app.opt.window_borders == BORDERS_THIN;
    // the panes of this layer with an outline of their state (found once, not for each cell)
    const Pane *outlined[16];
    s32 outlined_state[16], outlined_count = 0;
    for (s32 i = 0; i < app.pane_count && outlined_count < (s32)array_count(outlined); i++)
    {
        const Pane *p = app.panes[i];
        s32 state = p->z == z && !p->in_other_tab ? draw_outline_state(p) : ACT_IDLE;
        if (state != ACT_IDLE)
        {
            outlined[outlined_count] = p;
            outlined_state[outlined_count++] = state;
        }
    }
    for (s32 i = 0; i < app.divider_count; i++)
    {
        const Divider *d = &app.divs[i];
        if (d->z != z)
        {
            continue;
        }
        for (s32 k = 0; k < d->len; k++)
        {
            s32 x = d->vertical ? d->x : d->x + k, y = d->vertical ? d->y + k : d->y;
            s32 arms = d->vertical ? 1 | 2 : 4 | 8;
            if (d->vertical)
            {
                arms |= (draw_divider_kind(x - 1, y, z) == DIVIDER_HORIZONTAL ? 4 : 0) |
                        (draw_divider_kind(x + 1, y, z) == DIVIDER_HORIZONTAL ? 8 : 0);
            }
            else
            {
                arms |= (draw_divider_kind(x, y - 1, z) == DIVIDER_VERTICAL ? 1 : 0) |
                        (draw_divider_kind(x, y + 1, z) == DIVIDER_VERTICAL ? 2 : 0);
            }
            const Pane *ring = NULL;
            u32 color = app.opt.c_border;
            for (s32 j = 0, urgency = 0; j < outlined_count; j++)
            {
                if (activity_urgency(outlined_state[j]) > urgency && draw_on_ring(outlined[j], z, x, y))
                {
                    urgency = activity_urgency(outlined_state[j]);
                    color = draw_activity_color(outlined_state[j]);
                    ring = outlined[j];
                }
            }
            if (!ring && draw_on_ring(f, z, x, y))
            {
                ring = f, color = app.opt.c_border_active;
            }
            if (ring)
            { // (an arm stays where the outline goes on)
                arms = (draw_on_ring(ring, z, x, y - 1) && draw_divider_kind(x, y - 1, z) ? 1 : 0) |
                       (draw_on_ring(ring, z, x, y + 1) && draw_divider_kind(x, y + 1, z) ? 2 : 0) |
                       (draw_on_ring(ring, z, x - 1, y) && draw_divider_kind(x - 1, y, z) ? 4 : 0) |
                       (draw_on_ring(ring, z, x + 1, y) && draw_divider_kind(x + 1, y, z) ? 8 : 0);
                arms = arms ? arms : d->vertical ? 1 | 2 : 4 | 8; // (a one-cell piece: its own line)
            }
            screen_put(&app.scr, x, y, draw_border_glyphs[thin][arms], color, COLOR_DEFAULT);
        }
    }
}

static bool pane_is_holding(Pane *p)
{ // in a synchronized update (mode 2026)?
    if (!p->term || !pane_mode_on(p->term, GHOSTTY_MODE_SYNCHRONIZED_OUTPUT))
    {
        p->hold_since = 0;
        return false;
    }
    if (!p->hold_since)
    {
        p->hold_since = time_now_ms();
    }
    return time_now_ms() - p->hold_since < SYNC_HOLD_MS;
}

static void app_redraw_all(void)
{
    app.scr.repaint = true;
    app.layout_dirty = true;
    app.bar_dirty = true;
    app_title_dirty = true;
}

// a float's frame, with its program's name on top
static void draw_frame(const FloatLayer *f, s32 z)
{
    Pane *focus = pane_focused();
    bool active = focus && focus->z == z;
    u32 c = active ? app.opt.c_border_active : app.opt.c_border;
    for (s32 i = 0; i < app.pane_count && !active; i++)
    { // (its agent waits for you, is done or failed: the frame in that colour, as a tiled pane's outline)
        s32 state = app.panes[i]->z == z ? draw_outline_state(app.panes[i]) : ACT_IDLE;
        c = state != ACT_IDLE ? draw_activity_color(state) : c;
    }
    Screen *s = &app.scr;
    screen_frame(s, f->x, f->y, f->w, f->h, c, COLOR_DEFAULT);
    for (s32 i = 0; i < app.pane_count; i++)
    { // the name of what runs in it
        if (app.panes[i]->z != z)
        {
            continue;
        }
        const char *t = view_block_label(app.panes[i]->buffer_id); // (the name it was given, else its program's title)
        t = t ? t : title_get(app.panes[i]->buffer_id);
        if (t && *t && f->w > 8)
        {
            char label[200]; // (a title is at most 192 bytes)
            snprintf(label, sizeof label, " %s ", t);
            screen_text(s, f->x + 2, f->y, f->w - 4, label, c, COLOR_DEFAULT, active ? GHOSTTY_STYLE_FLAG_BOLD : 0);
        }
        break;
    }
}

// the bottom row, where the minibuffer opens: with no bar, what's going on (keys of
// a sequence, NORMAL mode) in its right corner
static bool draw_overlay_shown;

static u32 draw_status_color;

static bool draw_status_text(char *text, u64 n)
{
    char st[128];
    if (mode_status(st, sizeof st, &draw_status_color))
    {
        snprintf(text, n, " %s ", st);
        return true;
    }
    if (app.reconnecting)
    {
        snprintf(text, n, " reconnecting to Rex… ");
        return true;
    }
    return false;
}

#define DRAW_SIZES_MS 1000.0 // (how long the sizes stay after the last change, as Ghostty's resize-overlay-duration)

static void draw_sizes_show(void)
{
    if (app.opt.resize_overlay)
    {
        app.sizes_until = time_now_ms() + DRAW_SIZES_MS;
    }
}

static void draw_sizes(void)
{
    if (time_now_ms() >= app.sizes_until)
    {
        return;
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *p = app.panes[i];
        char text[32];
        s32 length = snprintf(text, sizeof text, " %d×%d ", p->w, p->h);
        s32 columns = length - 1; // ("×" is two bytes, one column)
        if (p->in_other_tab || p->w < columns || p->h < 1)
        {
            continue;
        }
        screen_text(&app.scr, p->x + (p->w - columns) / 2, p->y + p->h / 2, columns, text, app.opt.c_message,
                    app.opt.c_bar_bg, GHOSTTY_STYLE_FLAG_BOLD);
    }
}

static bool draw_overlay_wanted(char *text, u64 n, bool *error)
{
    *error = false;
    text[0] = 0;
    if (app.pick.on || app.opt.bar)
    {
        return false;
    }
    draw_status_text(text, n);
    return text[0];
}
