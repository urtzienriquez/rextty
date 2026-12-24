// rextty's modes, as in Neovim. NORMAL: keys move through the focused pane's
// text (normal*.c) and run rextty's own keys (keymap.c; space is the leader);
// nothing reaches the program. TERMINAL: every key goes to the program but
// ctrl+\ ctrl+n (back to NORMAL, as in Neovim's terminal) and the keys mapped for
// every mode. In a Neovim that's in a mode of its own (its terminal, insert...),
// ctrl+\ ctrl+n leaves that first (commands.c, nvim.c).
//
// In NORMAL mode the keymap sees a key first; a sequence of its that matches
// nothing goes to the text side instead, so "gt" (the keymap's) and "gg" (the
// text side's) both work. The clue box (like mini.clue) lists the keys that can
// follow when you stop in the middle of a sequence.

// One NORMAL command from TERMINAL mode (:normal with no keys, alt+space), as Vim's insert-mode ctrl+o: NORMAL
// until a command is done (a yank, a change, a binding, a : line), then TERMINAL again. Moving about (motions,
// scrolling, a search, a selection) is not a command: it goes on until one, or <Esc>.
typedef struct
{
    bool on;
    bool done; // a command ran: back once nothing is left unfinished (an operator, a sequence, the minibuffer)
} ModeTrip;
static ModeTrip mode_trip;

static void mode_note(s32 mode)
{
    app.mode = mode;
    AutocmdArgs args = {0};
    copy_text(args.mode, sizeof args.mode, mode == MODE_NORMAL ? "normal" : "terminal");
    autocmd_emit_later("mode_changed", &args);
}

static void mode_set(s32 mode)
{
    if (mode == app.mode)
    {
        if (mode == MODE_NORMAL)
        {
            normal_escape(); // (NORMAL again: what Esc does)
        }
        return;
    }
    mode_trip = (ModeTrip){0}; // (another mode ends the trip, whoever asked)
    mode_note(mode);
    if (mode == MODE_TERMINAL)
    {
        normal_exit();
        activity_seen(); // (an agent that ended while you were in NORMAL mode on its pane: seen now)
    }
    else
    {
        normal_sync();
    }
    app.bar_dirty = app.layout_dirty = true;
    clue_update();
}

static void mode_trip_start(void)
{
    if (app.mode != MODE_TERMINAL)
    {
        return;
    }
    mode_set(MODE_NORMAL);
    mode_trip.on = app.mode == MODE_NORMAL && normal_active(); // (no pane: no NORMAL mode)
    app.bar_dirty = true;
}

static bool mode_trip_on(void)
{
    return mode_trip.on;
}

// a NORMAL command ran (not a move): a trip ends once nothing is left unfinished
static void mode_trip_done(void)
{
    if (mode_trip.on)
    {
        mode_trip.done = true;
    }
}

// the trip stays NORMAL (:mode normal during it)
static void mode_trip_stay(void)
{
    if (mode_trip.on)
    {
        mode_trip = (ModeTrip){0};
        app.bar_dirty = true;
    }
}

// after a key and each tick: a trip whose command is done goes back to TERMINAL
static void mode_trip_check(void)
{
    if (!mode_trip.on || !mode_trip.done || app.mode != MODE_NORMAL || key_is_fed())
    {
        return;
    }
    if (app.pick.on || keymap_waiting() || normal_busy() || normal_selecting() || normal_walk_is_on())
    { // (or the program's cursor is on its way)
        return;
    }
    mode_set(MODE_TERMINAL);
    tutor_note("normal-once"); // (an exercise may wait for it)
}

static const char *mode_name(void)
{
    return app.mode == MODE_NORMAL ? "normal" : "terminal";
}

// a key of the text side's; one it has no use for after an operator (alt+h) ends that, and is the keymap's
static void mode_text_key(Key k)
{
    bool after_operator = normal_busy() && !normal_count_alone();
    if (after_operator && normal_canonical_key(k).cp == ':' && !(k.mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)) &&
        !normal_takes_key(k))
    { // (Vim's way to one's own text object: onoremap L :<C-u>normal! 0v$<CR>)
        normal_count_drop();
        command_line("");
        return;
    }
    if (!normal_key(k) && after_operator)
    {
        keymap_key(k), keymap_take_replay();
    }
}

static void mode_replay(KeymapReplay replay)
{
    bool before = keymap_set_unmapped(replay.unmapped);
    for (s32 i = 0; i < replay.count; i++)
    {
        if (i == 0 && replay.first_plain)
        {
            mode_text_key(replay.keys[i]);
        }
        else
        {
            mode_key(replay.keys[i]);
        }
    }
    keymap_set_unmapped(before);
}

static void mode_key(Key k)
{
    normal_sync();
    if (pane_focused())
    {
        pane_history_finish(pane_focused()); // (gg, a search, a count: all of its text)
    }
    bufferplugin_update(); // (the help's pane is known as the help once its text is there)
    if (!keymap_waiting() && normal_takes_key(k))
    { // (y, f or a sequence of the text side's: its key)
        mode_text_key(k);
        return;
    }
    // (after a count too, the keymap first: 3gt is its, with the count; 3gg the text side's, which keeps it)
    bool took = keymap_key(k);
    KeymapReplay replay = keymap_take_replay();
    if (replay.count)
    { // (a sequence of the keymap's that matched nothing: gg, after the g of gt)
        mode_replay(replay);
    }
    else if (!took)
    {
        mode_text_key(k);
    }
}

// NORMAL, or (NORMAL) for one command, as Vim's -- (insert) --
static const char *mode_normal_word(void)
{
    return mode_trip.on ? "(NORMAL)" : "NORMAL";
}

static bool mode_status_parts(ModeStatus *status)
{
    const Options *o = &app.opt;
    bool normal = app.mode == MODE_NORMAL;
    *status = (ModeStatus){0};
    status->color = normal ? 0 : o->c_mode_terminal; // (the bar's tint: NORMAL has none)
    if (keymap_waiting() && keymap_status(status->keys, sizeof status->keys))
    {
        copy_text(status->mode, sizeof status->mode, normal ? mode_normal_word() : "TERMINAL");
        return true;
    }
    if (normal && normal_status(status))
    {
        if (!strcmp(status->mode, "NORMAL"))
        {
            copy_text(status->mode, sizeof status->mode, mode_normal_word());
        }
        if (status->mode[0] == 'V')
        {
            status->color = o->c_mode_visual;
        }
        return true;
    }
    if (keymap_status(status->mode, sizeof status->mode))
    { // a mode of the Rex init.lua's
        return true;
    }
    if (!normal && !o->bar)
    {
        return false; // (with no bar, nothing over the program's text)
    }
    copy_text(status->mode, sizeof status->mode, normal ? mode_normal_word() : "TERMINAL");
    return true;
}

// with no bar, the corner also says when a pane is zoomed and how many floating panes are minimized (the bar's tab
// says it otherwise)
static bool mode_status(char *buf, u64 n, u32 *color)
{
    ModeStatus status;
    bool any = mode_status_parts(&status);
    char zoom[40] = "";
    if (!app.opt.bar && (app.zoomed || app.minimized_count))
    {
        char minimized[24] = "";
        if (app.minimized_count)
        {
            snprintf(minimized, sizeof minimized, DRAW_ICON_MINIMIZED " %d", app.minimized_count); // (the bar's)
        }
        snprintf(zoom, sizeof zoom, "%s%s%s%s", app.zoomed ? DRAW_ICON_ZOOMED : "",
                 app.zoomed && minimized[0] ? "  " : "", minimized, any ? "  " : "");
    }
    *color = any ? status.color : 0;
    if (!any && !zoom[0])
    {
        return false;
    }
    if (!any)
    {
        status = (ModeStatus){0};
    }
    // (each part bounded: the line fits the callers' 128 bytes)
    snprintf(buf, n, "%.24s%.20s%s%.40s%s%.39s", zoom, status.mode, status.keys[0] ? "  " : "", status.keys,
             status.where[0] ? "  " : "", status.where);
    return true;
}

// ---------------------------------------------------------------------------
// the clue box

typedef struct
{
    char mode;      // n v o t
    char keys[128]; // labels, joined by spaces
    char name[64];
} Group;

// the groups, defaults and the config's, in their own arena
static Arena *clue_arena;
static Group *clue_groups;
static s32 clue_group_count, clue_group_capacity;
static bool clue_defaults_in;

static const struct
{
    char mode;
    const char *lhs, *name;
} clue_default_groups[] = {
    {'n', "<C-w>", "window"},     {'n', "Z", "quit"},
    {'n', "<leader>f", "find"},   {'n', "<leader>s", "session"},
    {'n', "<leader>t", "tab"},    {'n', "<leader>w", "window"},
    {'n', "<leader>b", "buffer"}, {'n', "g", "go"},
    {'n', "z", "view"},           {'n', "[", "previous"},
    {'n', "]", "next"},           {'v', "g", "go"},
    {'v', "z", "view"},           {'v', "i", "inside"},
    {'v', "a", "around"},         {'o', "i", "inside"},
    {'o', "a", "around"},         {'o', "g", "go"},
};

static void clue_label_keymap(Key k, char *buf, u64 n)
{
    key_name(key_spelling_denormalize(k), buf, n);
} // (normalized)

// "<leader>w" -> "<Space> w"
static bool clue_lhs_labels(const char *lhs, char *out, u64 n)
{
    u64 used = 0;
    out[0] = 0;
    for (const char *p = lhs; *p;)
    {
        u64 len;
        const char *gt = p[0] == '<' ? strchr(p + 1, '>') : NULL;
        if (gt && gt - p >= 2)
        {
            len = (u64)(gt - p + 1);
        }
        else
        {
            len = strnlen(p, (u64)utf8_len((u8)*p)); // (a broken character at the end: not past it)
        }
        char tok[64], lab[32];
        snprintf(tok, sizeof tok, "%.*s", (s32)MIN(len, sizeof tok - 1), p);
        if (!strcasecmp(tok, "<leader>"))
        {
            clue_label_keymap(key_spelling_normalize(app.opt.leader), lab, sizeof lab);
        }
        else
        {
            Key k;
            if (!key_parse(tok, &k))
            {
                return false;
            }
            clue_label_keymap(key_spelling_normalize(k), lab, sizeof lab);
        }
        s32 w = snprintf(out + used, n - used, "%s%s", used ? " " : "", lab);
        if (w < 0 || (u64)w >= n - used)
        {
            return false;
        }
        used += (u64)w;
        p += len;
    }
    return used > 0;
}

static char mode_char(const char *mode)
{
    if (!strcmp(mode, "leader") || !strcmp(mode, "n") || !strcmp(mode, "normal") || !strcmp(mode, "copy"))
    {
        return 'n';
    }
    if (!strcmp(mode, "t") || !strcmp(mode, "terminal"))
    {
        return 't';
    }
    if (!strcmp(mode, "v") || !strcmp(mode, "x") || !strcmp(mode, "visual"))
    {
        return 'v';
    }
    if (!strcmp(mode, "o"))
    {
        return 'o';
    }
    return 0;
}

static void clue_group_add(char mode, const char *labels, const char *name)
{
    for (s32 i = 0; i < clue_group_count; i++)
    {
        if (clue_groups[i].mode == mode && !strcmp(clue_groups[i].keys, labels))
        {
            snprintf(clue_groups[i].name, sizeof clue_groups[i].name, "%s", name);
            return;
        }
    }
    if (!clue_arena)
    {
        clue_arena = arena_create(8 * 1024);
    }
    Group *g = arena_array_push(clue_arena, clue_groups, clue_group_count, clue_group_capacity);
    g->mode = mode;
    snprintf(g->keys, sizeof g->keys, "%s", labels);
    snprintf(g->name, sizeof g->name, "%s", name);
}

static void clue_group_defaults(void);

static void clue_group_set(const char *mode, const char *lhs, const char *name)
{
    clue_group_defaults(); // (first: the user's replace them)
    char m = mode_char(mode), labels[128], full[160];
    if (!m || !clue_lhs_labels(lhs, labels, sizeof labels))
    {
        return;
    }
    if (!strcmp(mode, "leader"))
    {
        char l[32];
        clue_label_keymap(key_spelling_normalize(app.opt.leader), l, sizeof l);
        snprintf(full, sizeof full, "%s %s", l, labels);
    }
    else
    {
        snprintf(full, sizeof full, "%s", labels);
    }
    clue_group_add(m, full, name);
}

static void clue_groups_clear(void)
{
    arena_release(clue_arena);
    clue_arena = NULL;
    clue_groups = NULL;
    clue_group_count = clue_group_capacity = 0;
    clue_defaults_in = false;
}

static void clue_group_defaults(void)
{
    if (clue_defaults_in)
    {
        return;
    }
    clue_defaults_in = true;
    for (u64 i = 0; i < array_count(clue_default_groups); i++)
    {
        char l[128];
        if (clue_lhs_labels(clue_default_groups[i].lhs, l, sizeof l))
        {
            clue_group_add(clue_default_groups[i].mode, l, clue_default_groups[i].name);
        }
    }
}

static const char *clue_group_name(char mode, const char *labels)
{
    clue_group_defaults();
    for (s32 i = clue_group_count - 1; i >= 0; i--)
    {
        if (clue_groups[i].mode == mode && !strcmp(clue_groups[i].keys, labels))
        {
            return clue_groups[i].name;
        }
    }
    return NULL;
}

typedef struct
{
    char key[32];
    char desc[96];
    s32 more; // bindings that go on past this key (a group)
} Clue;

#define MAX_PREFIX 8
static struct
{
    char prefix[MAX_PREFIX][32];
    s32 np;
    char mode;
    Clue list[160];
    s32 n;
} clue_box;

static const s32 KM_SIDE = 1, COPY_SIDE = 2;

static void clue_add(void *context, const Key *keys, s32 n, const char *desc)
{
    void (*lab)(Key, char *, u64) = context == &KM_SIDE ? clue_label_keymap : key_name;
    if (n <= clue_box.np)
    {
        return;
    }
    char l[32];
    for (s32 i = 0; i < clue_box.np; i++)
    {
        lab(keys[i], l, sizeof l);
        if (strcmp(l, clue_box.prefix[i]))
        {
            return;
        }
    }
    lab(keys[clue_box.np], l, sizeof l);
    bool group = n > clue_box.np + 1;
    for (s32 i = 0; i < clue_box.n; i++)
    {
        if (!strcmp(clue_box.list[i].key, l))
        { // (the first one wins: the keymap's, the user's)
            if (group)
            {
                clue_box.list[i].more++;
            }
            return;
        }
    }
    if (clue_box.n == (s32)array_count(clue_box.list))
    {
        return;
    }
    Clue *c = &clue_box.list[clue_box.n++];
    snprintf(c->key, sizeof c->key, "%s", l);
    snprintf(c->desc, sizeof c->desc, "%s", group ? "" : desc ? desc : "");
    c->more = group;
}

// what's typed so far: the prefix (labels) and the mode; false if nothing waits
static bool clue_context(bool *keymap_side)
{
    Key keys[MAX_PREFIX];
    char mode = app.mode == MODE_NORMAL ? 'n' : 't';
    s32 count = app.mode == MODE_NORMAL ? normal_pending(keys, MAX_PREFIX, &mode) : 0;
    *keymap_side = keymap_waiting();
    if (*keymap_side)
    {
        count = keymap_pending(keys, MAX_PREFIX);
    }
    for (s32 i = 0; i < count; i++)
    {
        key_name(*keymap_side ? key_spelling_denormalize(keys[i]) : keys[i], clue_box.prefix[i],
                 sizeof clue_box.prefix[i]);
    }
    clue_box.np = count;
    clue_box.mode = mode;
    return count > 0;
}

// After m, ' or `: the marks there are, as mini.clue shows them: each with its line and its text (another pane's:
// the pane's name too); after m, what a new one can be. False if no mark's name is awaited.
static bool clue_marks(void)
{
    bool setting;
    if (!normal_waits_for_mark(&setting))
    {
        return false;
    }
    Pane *pane = pane_focused();
    ArenaTemp scratch = scratch_begin(NULL);
    MarkInfo *items;
    s32 count = mark_list(scratch.arena, pane ? pane->buffer_id : "", &items);
    for (s32 i = 0; i < count && clue_box.n < (s32)array_count(clue_box.list) - 2; i++)
    {
        const MarkInfo *info = &items[i];
        Clue *c = &clue_box.list[clue_box.n++];
        snprintf(c->key, sizeof c->key, "%c", info->name);
        c->more = 0;
        bool elsewhere = !pane || strcmp(info->block_id, pane->buffer_id);
        const char *title = elsewhere ? title_get(info->block_id) : NULL;
        if (!info->line)
        { // (its pane isn't in the session shown)
            snprintf(c->desc, sizeof c->desc, "%.50s  (another session)", info->text);
        }
        else
        {
            snprintf(c->desc, sizeof c->desc, "%d  %.30s%s%.50s", info->line, title ? title : "", title ? " › " : "",
                     info->text);
        }
    }
    scratch_end(scratch);
    if (setting)
    {
        snprintf(clue_box.list[clue_box.n].key, sizeof clue_box.list[0].key, "a-z");
        snprintf(clue_box.list[clue_box.n++].desc, sizeof clue_box.list[0].desc, "a mark of this buffer");
        snprintf(clue_box.list[clue_box.n].key, sizeof clue_box.list[0].key, "A-Z");
        snprintf(clue_box.list[clue_box.n++].desc, sizeof clue_box.list[0].desc, "a mark of any buffer, kept");
    }
    return true;
}

static s32 clue_cmp(const void *a, const void *b)
{
    const char *x = ((const Clue *)a)->key, *y = ((const Clue *)b)->key;
    bool sx = x[0] != '<' || !x[1], sy = y[0] != '<' || !y[1]; // one character first, then <C-x> and the like
    if (sx != sy)
    {
        return sx ? -1 : 1;
    }
    s32 c = strcasecmp(x, y);
    return c ? c : -strcmp(x, y); // (a before A)
}

static void clue_build(void)
{
    bool keymap_side, marks = false;
    clue_box.n = 0;
    if (!clue_context(&keymap_side))
    {
        return;
    }
    if (keymap_side)
    {
        keymap_each_continuation(clue_add, (void *)&KM_SIDE);
        if (app.mode == MODE_NORMAL && (!normal_busy() || normal_count_alone()))
        {
            normal_each_binding(clue_box.mode, clue_add, (void *)&COPY_SIDE);
        }
    }
    else if (!(marks = clue_marks()))
    {
        normal_each_binding(clue_box.mode, clue_add, (void *)&COPY_SIDE);
    }
    char labels[160];
    u64 used = 0;
    labels[0] = 0;
    for (s32 i = 0; i < clue_box.np; i++)
    {
        used += (u64)snprintf(labels + MIN(used, sizeof labels), sizeof labels - MIN(used, sizeof labels), "%s%s",
                              i ? " " : "", clue_box.prefix[i]);
    }
    for (s32 i = 0; i < clue_box.n; i++)
    {
        Clue *c = &clue_box.list[i];
        if (!c->more || c->desc[0])
        {
            continue;
        }
        char full[200];
        snprintf(full, sizeof full, "%s %s", labels, c->key);
        const char *g = clue_group_name(clue_box.mode, full);
        if (g)
        {
            snprintf(c->desc, sizeof c->desc, "+%s", g);
        }
        else
        {
            snprintf(c->desc, sizeof c->desc, "+%d key%s", c->more, c->more > 1 ? "s" : "");
        }
    }
    if (!marks)
    {
        qsort(clue_box.list, (u64)clue_box.n, sizeof *clue_box.list, clue_cmp); // (marks: in :marks' order)
    }
}

static char clue_shown_signature[200]; // what the box is for (the mode and the keys so far)

static void clue_update(void)
{
    bool keymap_side;
    char sig[200] = "";
    if (!app.pick.on && clue_context(&keymap_side))
    {
        u64 used = (u64)snprintf(sig, sizeof sig, "%c", clue_box.mode);
        for (s32 i = 0; i < clue_box.np; i++)
        {
            used += (u64)snprintf(sig + MIN(used, sizeof sig), sizeof sig - MIN(used, sizeof sig), " %s",
                                  clue_box.prefix[i]);
        }
    }
    if (!strcmp(sig, clue_shown_signature))
    {
        return;
    }
    snprintf(clue_shown_signature, sizeof clue_shown_signature, "%s", sig);
    if (!sig[0] || app.opt.clue_delay_ms < 0)
    {
        if (app.clue_on)
        {
            app.layout_dirty = true; // (uncover what it hid)
        }
        app.clue_on = false;
        app.clue_at = 0;
        return;
    }
    if (app.clue_on)
    {
        app.layout_dirty = true; // (shown already: the next keys at once)
    }
    else
    {
        app.clue_at = time_now_ms() + app.opt.clue_delay_ms;
    }
}

static void clue_tick(f64 now, f64 *wake)
{
    if (!app.clue_at)
    {
        return;
    }
    if (now >= app.clue_at)
    {
        app.clue_at = 0;
        app.clue_on = true;
        app.layout_dirty = true;
    }
    else
    {
        *wake = MIN(*wake, app.clue_at);
    }
}

static void clue_draw(void)
{
    if (!app.clue_on)
    {
        return;
    }
    clue_build();
    if (!clue_box.n)
    {
        return;
    }
    Screen *s = &app.scr;
    const Options *o = &app.opt;
    s32 keyw = 1, descw = 1;
    for (s32 i = 0; i < clue_box.n; i++)
    {
        keyw = MAX(keyw, screen_text_columns(clue_box.list[i].key));
        descw = MAX(descw, MIN(screen_text_columns(clue_box.list[i].desc), 36));
    }
    s32 bottom = MIN(picker_top(), s->rows - 1) - 1; // (the last row: the echo area)
    s32 inner = MAX(bottom - 2, 1);                  // rows inside the frame, below the top row
    s32 h = MIN(clue_box.n, inner), ncol = (clue_box.n + h - 1) / h;
    h = (clue_box.n + ncol - 1) / ncol;
    s32 colw = keyw + 2 + descw;
    s32 width = ncol * colw + (ncol - 1) * 3 + 4;
    if (width > s->cols - 2)
    { // too wide: shorter descriptions
        descw = MAX(((s->cols - 6 - (ncol - 1) * 3) / ncol) - keyw - 2, 3);
        colw = keyw + 2 + descw;
        width = MIN(ncol * colw + (ncol - 1) * 3 + 4, s->cols);
    }
    s32 x0 = MAX(s->cols - width - 1, 0), y0 = MAX(bottom - (h + 2) + 1, 0);
    u32 bg = o->c_tab_bg, frame = o->c_border_active;
    screen_fill(s, x0, y0, width, h + 2, COLOR_DEFAULT, bg);
    if (app.overlay_count < (s32)array_count(app.overlays))
    {
        app.overlays[app.overlay_count++] = (OverlayBox){x0, y0, width, h + 2};
    }
    screen_frame(s, x0, y0, width, h + 2, frame, bg);
    char title[200];
    u64 used = (u64)snprintf(title, sizeof title, " ");
    for (s32 i = 0; i < clue_box.np; i++)
    {
        used += (u64)snprintf(title + MIN(used, sizeof title), sizeof title - MIN(used, sizeof title), "%s",
                              clue_box.prefix[i]);
    }
    snprintf(title + MIN(used, sizeof title - 1), sizeof title - MIN(used, sizeof title - 1), " ");
    screen_text(s, x0 + 2, y0, width - 4, title, frame, bg, GHOSTTY_STYLE_FLAG_BOLD); // (as a float's)
    for (s32 i = 0; i < clue_box.n; i++)
    {
        s32 col = i / h, row = i % h;
        s32 x = x0 + 2 + col * (colw + 3), y = y0 + 1 + row;
        const Clue *c = &clue_box.list[i];
        screen_text(s, x, y, keyw, c->key, o->c_tab_fg, bg, GHOSTTY_STYLE_FLAG_BOLD);
        screen_text(s, x + keyw + 2, y, MIN(descw, x0 + width - 2 - (x + keyw + 2)), c->desc,
                    c->more ? o->c_match : COLOR_PALETTE(6), bg, 0); // (as the pickers' <F1>)
    }
}
