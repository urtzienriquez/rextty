// The session's view: its tabs, the active tab's layout, and the rectangle of every pane
// and border.

// the block nearest a split's border: follow `after` (or `before`) down
static const char *view_edge_block(const Json *node, bool take_after)
{
    for (s32 depth = 0; node && depth < 64; depth++)
    {
        const char *id = json_get_str(node, "block_id", NULL);
        if (id)
        {
            return id;
        }
        const Json *sp = json_get(node, "split");
        node = json_get(sp, take_after ? "after" : "before");
    }
    return "";
}

static void view_add_divider(Divider d)
{
    if (d.len <= 0)
    {
        return;
    }
    *arena_array_push(app_arena(), app.divs, app.divider_count, app.divider_capacity) = d;
}

static s32 view_placing_z;          // the layer being laid out (0: the tiled layout)
static bool view_placing_other_tab; // the tabs not shown, laid out at no size

static void view_place_block(const char *id, s32 x, s32 y, s32 w, s32 h)
{
    const char *buffer_id = view_buffer_of(id);
    s32 at = 0;
    while (at < app.pane_count && strcmp(app.panes[at]->block_id, id) != 0)
    {
        at++;
    }
    Pane *p = at < app.pane_count ? app.panes[at] : NULL;
    if (!p || strcmp(p->buffer_id, buffer_id) != 0)
    { // (new, or a window that shows another buffer now)
        if (p)
        {
            pane_free(p);
        }
        else
        {
            arena_array_push(app_arena(), app.panes, app.pane_count, app.pane_capacity);
        }
        p = pane_new(id, buffer_id);
        p->gen = ++app.next_gen;
        app.panes[at] = p;
        if (!activity_get(buffer_id))
        {
            pane_block_method_with(buffer_id, "process", "{}", title_on_process, buffer_id,
                                   strlen(buffer_id) + 1); // (its program and directory)
        }
    }
    p->seen = true;
    p->z = view_placing_z;
    p->in_other_tab = view_placing_other_tab;
    p->x = x;
    p->y = y;
    if (p->w && p->w != MAX(w, 0))
    {
        p->resized_at = time_now_ms();
    }
    p->w = MAX(w, 0);
    p->h = MAX(h, 0);
}

// the smallest a pane may get (nested splits add theirs up)
enum
{
    MIN_PANE_COLS = 1,
    MIN_PANE_ROWS = 1
};

// the least room a layout node needs along one axis (across: its panes side by side)
static s32 view_min_size(const Json *node, bool across, s32 depth)
{
    if (!node || depth > 64)
    {
        return 1;
    }
    if (json_get_str(node, "block_id", NULL))
    {
        return across ? MIN_PANE_COLS : MIN_PANE_ROWS;
    }
    const Json *sp = json_get(node, "split");
    if (!sp)
    {
        return 1;
    }
    s32 a = view_min_size(json_get(sp, "before"), across, depth + 1),
        b = view_min_size(json_get(sp, "after"), across, depth + 1);
    bool same = !strcmp(json_get_str(sp, "direction", "horizontal"), "horizontal") == across;
    return same ? a + b + 1 : MAX(a, b);
}

// where a divider may go: each side keeps its minimum, or a fair share when there isn't room
static void view_side_limits(s32 usable, s32 min_a, s32 min_b, s32 *lo, s32 *hi)
{
    if (min_a + min_b > usable)
    { // (too small for both: split what there is in proportion)
        min_a = MAX(1, (s32)((f64)usable * min_a / (min_a + min_b)));
        min_b = MAX(1, usable - min_a);
    }
    *lo = MIN(min_a, usable - 1);
    *hi = MAX(usable - min_b, *lo);
}

// split n cells by ratio, leaving one for the divider: the first part's size
static s32 view_divide(s32 n, f64 ratio, s32 min_a, s32 min_b)
{
    s32 usable = n - 1;
    if (usable < 2)
    {
        return MAX(usable, 0);
    }
    s32 lo, hi, a = (s32)(usable * ratio + 0.5);
    view_side_limits(usable, min_a, min_b, &lo, &hi);
    return MIN(MAX(a, lo), hi);
}

// a layout with no room: its panes stay (with their streams and NORMAL mode), at no size
static void view_layout_hidden(const Json *node, s32 depth)
{
    if (!node || depth > 64)
    {
        return;
    }
    const char *id = json_get_str(node, "block_id", NULL);
    if (id)
    {
        view_place_block(id, 0, 0, 0, 0);
        return;
    }
    const Json *sp = json_get(node, "split");
    if (sp)
    {
        view_layout_hidden(json_get(sp, "before"), depth + 1), view_layout_hidden(json_get(sp, "after"), depth + 1);
    }
}

static void view_layout_node(const Json *node, s32 x, s32 y, s32 w, s32 h, s32 depth)
{
    if (!node || depth > 64)
    {
        return;
    }
    if (w <= 0 || h <= 0)
    {
        view_layout_hidden(node, depth);
        return;
    }
    const char *id = json_get_str(node, "block_id", NULL);
    if (id)
    {
        view_place_block(id, x, y, w, h);
        return;
    }
    const Json *sp = json_get(node, "split");
    if (!sp)
    {
        return;
    }
    f64 ratio = MAX(0, MIN(json_get_num(sp, "ratio", 0.5), 1)); // (out of range it would overflow)
    const Json *before = json_get(sp, "before"), *after = json_get(sp, "after");
    Divider d = {0};
    d.z = view_placing_z;
    copy_text(d.before, sizeof d.before, view_edge_block(before, true));
    copy_text(d.after, sizeof d.after, view_edge_block(after, false));
    bool across = !strcmp(json_get_str(sp, "direction", "horizontal"), "horizontal");
    d.min_a = view_min_size(before, across, depth + 1);
    d.min_b = view_min_size(after, across, depth + 1);
    if (across)
    {
        s32 a = view_divide(w, ratio, d.min_a, d.min_b);
        view_layout_node(before, x, y, a, h, depth + 1);
        d.x = x + a, d.y = y, d.len = h, d.vertical = true, d.start = x, d.size = w;
        view_add_divider(d);
        view_layout_node(after, x + a + 1, y, w - a - 1, h, depth + 1);
    }
    else
    {
        s32 a = view_divide(h, ratio, d.min_a, d.min_b);
        view_layout_node(before, x, y, w, a, depth + 1);
        d.x = x, d.y = y + a, d.len = w, d.vertical = false, d.start = y, d.size = h;
        view_add_divider(d);
        view_layout_node(after, x, y + a + 1, w, h - a - 1, depth + 1);
    }
}

static const Json *view_tab_block(const Json *tab, const char *block_id, const Json **layer)
{
    const Json *layers = json_get(tab, "layers");
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        const Json *blocks = json_get(l, "blocks");
        for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
        {
            if (!strcmp(json_get_str(b, "block_id", ""), block_id))
            {
                if (layer)
                {
                    *layer = l;
                }
                return b;
            }
        }
    }
    return NULL;
}

static bool view_tab_has_block(const Json *tab, const char *block_id)
{
    return view_tab_block(tab, block_id, NULL) != NULL;
}

static const Json *view_active_tab_json(void)
{
    const Json *active = view_tab_json(app.active_tab), *tabs = json_get(app.view, "windows");
    return active || !tabs ? active : tabs->child;
}

// A block's own name (session.set_block_label) from its view, or NULL while it has the one Rex made up: its flavor,
// the flavor's last word ("shell"), "Block " and the end of its id, or a name starting with its creator (as rex-ox
// tells them).
static const char *view_label_of(const Json *block)
{
    const char *label = json_get_str(block, "label", ""), *flavor = json_get_str(block, "flavor", "");
    const char *block_id = json_get_str(block, "block_id", "");
    const char *short_flavor = strrchr(flavor, '.') ? strrchr(flavor, '.') + 1 : flavor;
    u64 id_length = strlen(block_id);
    char made_up[32] = "";
    if (id_length >= 8)
    {
        snprintf(made_up, sizeof made_up, "Block %s", block_id + id_length - 8);
    }
    if (!*label || !strcmp(label, flavor) || !strcmp(label, short_flavor) || !strcmp(label, made_up) ||
        !strncmp(label, TERMINAL_CREATOR, strlen(TERMINAL_CREATOR)))
    {
        return NULL;
    }
    return label;
}

// a pane's own name, from the shown session's view
static const char *view_block_label(const char *block_id)
{
    const Json *tabs = json_get(app.view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        const Json *block = view_tab_block(w, block_id, NULL);
        if (block)
        {
            return view_label_of(block);
        }
    }
    return hidden_name(block_id);
}

// a block is in a layer of the tab that is shown (not minimized)
static bool view_block_is_shown(const Json *tab, const char *block_id)
{
    const Json *layer = NULL;
    return view_tab_block(tab, block_id, &layer) && strcmp(json_get_str(layer, "state", "normal"), "minimized") != 0;
}

// The tab's zoomed block, or NULL. A tab has two zooms (Rex's API 21): the floating layers' (zoomed_block_id), in
// front of everything, and the layout's (tiled_zoomed_block_id), behind the floating panes. The first that is in a
// shown layer is the one that changes what is drawn (as rex-rune: a zoom in a minimized layer draws the layers).
static const char *view_zoomed_block(const Json *tab)
{
    const char *names[] = {"zoomed_block_id", "tiled_zoomed_block_id"};
    for (u64 i = 0; i < array_count(names); i++)
    {
        const char *block_id = json_get_str(tab, names[i], NULL);
        if (block_id && *block_id && view_block_is_shown(tab, block_id))
        {
            return block_id;
        }
    }
    return NULL;
}

static bool view_tab_zoomed(const char *window_id)
{
    return view_zoomed_block(view_tab_json(window_id)) != NULL;
}

// the tab's floating panes that are minimized (their programs still running)
static s32 view_tab_minimized_count(const char *window_id)
{
    const Json *layers = json_get(view_tab_json(window_id), "layers");
    s32 count = 0;
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        count += !strcmp(json_get_str(l, "state", "normal"), "minimized");
    }
    return count;
}

static void view_relayout(void)
{
    app.divider_count = 0;
    app.top = app.opt.bar == 1 ? 1 : 0;
    app.height = app.rows - (app.opt.bar ? 1 : 0);
    for (s32 i = 0; i < app.pane_count; i++)
    {
        app.panes[i]->seen = false;
    }
    const Json *win = view_active_tab_json();
    if (win)
    {
        const char *zoomed = view_zoomed_block(win);
        s32 minimized_count = view_tab_minimized_count(json_get_str(win, "window_id", ""));
        if (app.zoomed != (zoomed != NULL) || app.minimized_count != minimized_count)
        {
            app.bar_dirty = true; // (the indicators)
        }
        app.zoomed = zoomed != NULL;
        app.minimized_count = minimized_count;
        const Json *layers = json_get(win, "layers");
        const Json *zoomed_layer = NULL; // (a zoomed block in a float fills the tab, alone)
        bool zoom_floats = zoomed && view_tab_block(win, zoomed, &zoomed_layer) &&
                           strcmp(json_get_str(zoomed_layer, "kind", ""), "tiled") != 0;
        app.float_count = 0;
        view_placing_z = 0;
        if (zoom_floats)
        {
            for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
            {
                view_layout_hidden(json_get(l, "layout"), 0); // (the others stay, at no size)
            }
            view_place_block(zoomed, 0, app.top, app.cols, app.height);
        }
        else
        {
            for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
            { // back to front
                if (!strcmp(json_get_str(l, "kind", ""), "tiled"))
                {
                    view_placing_z = 0;
                    if (zoomed)
                    {
                        view_layout_hidden(json_get(l, "layout"), 0); // (the others stay, at no size)
                        view_place_block(zoomed, 0, app.top, app.cols, app.height);
                    }
                    else
                    {
                        view_layout_node(json_get(l, "layout"), 0, app.top, app.cols, app.height, 0);
                    }
                    continue;
                }
                if (!strcmp(json_get_str(l, "state", "normal"), "minimized") ||
                    app.float_count == (s32)array_count(app.floats))
                { // (not shown: kept, hidden)
                    view_layout_hidden(json_get(l, "layout"), 0);
                    continue;
                }
                const Json *bd = json_get(l, "bounds");
                f64 bx = 0.1, by = 0.1, bw = 0.8, bh = 0.8;
                if (bd && bd->type == J_ARR && json_len(bd) == 4)
                {
                    const Json *c = bd->child;
                    bx = c->n, by = c->next->n, bw = c->next->next->n, bh = c->next->next->next->n;
                }
                else if (bd && bd->type == J_OBJ)
                {
                    bx = json_get_num(bd, "x", bx), by = json_get_num(bd, "y", by);
                    bw = json_get_num(bd, "w", json_get_num(bd, "width", bw)),
                    bh = json_get_num(bd, "h", json_get_num(bd, "height", bh));
                }
                // (fractions of the window: one out of range would overflow, or put the float out of sight)
                bx = MAX(0, MIN(bx, 1)), by = MAX(0, MIN(by, 1)), bw = MAX(0, MIN(bw, 1)), bh = MAX(0, MIN(bh, 1));
                FloatLayer *f = &app.floats[app.float_count];
                f->x = (s32)(bx * app.cols + 0.5), f->y = app.top + (s32)(by * app.height + 0.5);
                f->w = MIN((s32)(bw * app.cols + 0.5), app.cols - f->x),
                f->h = MIN((s32)(bh * app.height + 0.5), app.top + app.height - f->y);
                if (f->w < 4 || f->h < 3)
                { // (too small to draw: kept, hidden)
                    view_layout_hidden(json_get(l, "layout"), 0);
                    continue;
                }
                view_placing_z = ++app.float_count;
                view_layout_node(json_get(l, "layout"), f->x + 1, f->y + 1, f->w - 2, f->h - 2, 0); // (inside a frame)
            }
        }
        view_placing_z = 0;
    }
    // the other tabs' panes stay too, at no size: going back to a tab shows terminals already there, with no new
    // stream and no snapshot of their scrollback to wait for (a long one takes a moment)
    const Json *tabs = json_get(app.view, "windows");
    view_placing_other_tab = true;
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        const Json *layers = w != win ? json_get(w, "layers") : NULL;
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            view_layout_hidden(json_get(l, "layout"), 0);
        }
    }
    for (s32 i = 0; i < app.hidden_count; i++)
    { // (the hidden panes' too, for the same reason; one that a view from before still has in a tab is there)
        const Pane *p = pane_by_id(app.hidden[i].block_id);
        if (!p || !p->seen)
        {
            view_place_block(app.hidden[i].block_id, 0, 0, 0, 0);
        }
    }
    view_placing_other_tab = false;
    s32 k = 0; // drop the panes that left the view
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (app.panes[i]->seen)
        {
            app.panes[k++] = app.panes[i];
        }
        else
        {
            pane_free(app.panes[i]);
        }
    }
    app.pane_count = k;
    pane_number_new();
    pane_own_blocks();
    pane_open_all();
    for (s32 i = 0; i < app.pane_count; i++)
    {
        pane_send_resize(app.panes[i]); // (a new pane, or a border moved: at once; nothing if it is the one asked)
    }
    app.layout_dirty = true;
}

// A program named like a version ("2.1.345": Claude Code runs from a file named
// after its version) says nothing; the program's own title does better.
static bool title_version_like(const char *s)
{
    bool digit = false;
    for (; *s; s++)
    {
        if (*s >= '0' && *s <= '9')
        {
            digit = true;
        }
        else if (!strchr(".-+_", *s))
        {
            return false;
        }
    }
    return digit;
}

// the tab's name from the foreground program, as the lists name it ("claude"); "" when that is only a version: the
// program's own title instead
static void title_set_program(const char *block_id, const Json *foreground)
{
    char program[64] = "";
    activity_program_name(foreground, program, sizeof program);
    title_set(block_id, title_version_like(program) ? "" : program);
    bufferplugin_update(); // (the buffertype is the program's)
}

static void title_on_process(void *context, const Json *payload, const Json *error)
{
    char *id = context;
    const Json *foreground = json_get(payload, "foreground");
    if (json_get_str(foreground, "name", NULL) && !error)
    {
        title_set_program(id, foreground);
        activity_event(app.session_id, id, "process_changed", payload); // (its directory, for new shells)
        app.bar_dirty = true;
    }
}

static bool view_has_block(const Json *view, const char *id)
{
    const Json *tabs = json_get(view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        if (view_tab_has_block(w, id))
        {
            return true;
        }
    }
    return false;
}

// the names of closed panes go (else they pile up for as long as the session lives)
static void title_forget(const Json *view)
{
    s32 k = 0;
    for (s32 i = 0; i < app.title_count; i++)
    {
        bool keep = view_has_block(view, app.titles[i].block_id) || hidden_has(app.titles[i].block_id);
        for (s32 j = 0; j < app.kept_count && !keep; j++)
        { // (the session gone back to has its names at once)
            keep = !strcmp(app.kept_panes[j]->block_id, app.titles[i].block_id);
        }
        if (keep)
        {
            app.titles[k++] = app.titles[i];
        }
    }
    app.title_count = k;
}

// The panes a new view of the same session has that the old one hadn't, and those it lost: buffer_opened and
// buffer_closed, or buffer_shown and buffer_hidden for one that is or was hidden (queued: they run once the new view is
// in).
static void view_emit_opened_closed(const Json *old_view, const Json *new_view)
{
    if (!old_view || strcmp(json_get_str(old_view, "session_id", ""), json_get_str(new_view, "session_id", "")) != 0)
    {
        return; // (another session, or the first view: nothing opened, it was there)
    }
    const Json *views[2] = {new_view, old_view};
    for (s32 k = 0; k < 2; k++)
    {
        const Json *tabs = json_get(views[k], "windows");
        for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
        {
            const Json *layers = json_get(w, "layers");
            for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
            {
                const Json *blocks = json_get(l, "blocks");
                for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
                {
                    const char *block_id = json_get_str(b, "block_id", "");
                    if (view_label_buffer(json_get_str(b, "label", "")))
                    {
                        continue; // (one more window on a buffer: none opened or closed)
                    }
                    if (!view_has_block(views[1 - k], block_id))
                    {
                        AutocmdArgs args = {0};
                        copy_text(args.pane, sizeof args.pane, block_id);
                        copy_text(args.tab, sizeof args.tab, json_get_str(w, "window_id", ""));
                        // (a pane that came with its terminal here was hidden)
                        const char *event = k ? (hidden_has(block_id) ? "buffer_hidden" : "buffer_closed")
                                              : (pane_by_id(block_id) ? "buffer_shown" : "buffer_opened");
                        config_emit_later(event, &args);
                    }
                }
            }
        }
    }
}

// The focus went to app.active_tab and app.focused, from these: what follows it. queue_events: the autocmds run from
// app_tick (a command, maybe one of Lua's, moved it), else now.
static void view_focus_moved(const char *left_tab, const char *left_block, bool queue_events)
{
    Pane *focused = pane_focused();
    char left_buffer[96];
    copy_text(left_buffer, sizeof left_buffer, app.focused_buffer);
    copy_text(app.focused_buffer, sizeof app.focused_buffer, focused ? focused->buffer_id : app.focused);
    bool buffer_changed = strcmp(left_buffer, app.focused_buffer) != 0;
    if (focused && (!focused->focus_order || strcmp(left_block, app.focused)))
    {
        focused->focus_order = ++app.focus_count;
    }
    target_note_used(app.focused_buffer);
    if (strcmp(left_block, app.focused))
    { // both panes whole (dimming, NORMAL's matches and cursor), the borders and the bar; nothing else changed
        Pane *left = left_block[0] ? pane_by_id(left_block) : NULL;
        if (left)
        {
            left->dirty = left->redraw = true;
        }
        if (focused)
        {
            focused->dirty = focused->redraw = true;
        }
        app.borders_dirty = app.bar_dirty = true;
        app.layout_dirty |= app.float_count > 0;
    }
    if (strcmp(left_block, app.focused) && app.type_at_focus_until)
    {                  // the editor :edit opened: the keys are its
        normal_sync(); // (NORMAL mode leaves its pane first, which keeps its place)
        if (time_now_ms() < app.type_at_focus_until && app.mode == MODE_NORMAL)
        {
            mode_set(MODE_TERMINAL);
        }
        app.type_at_focus_until = 0;
    }
    title_ask_names(app.focused_buffer);
    activity_seen();
    app_title_mark_dirty();
    if (strcmp(left_tab, app.active_tab))
    {
        AutocmdArgs args = {0};
        copy_text(args.tab, sizeof args.tab, app.active_tab);
        queue_events ? config_emit_later("tab_changed", &args) : config_emit_with("tab_changed", &args);
    }
    if (strcmp(left_block, app.focused) || buffer_changed)
    {
        if (left_block[0])
        {
            // (its window is gone, or shows another buffer now: the buffer)
            bool there = strcmp(left_block, app.focused) != 0 && pane_by_id(left_block);
            jump_focus_left(there ? left_block : left_buffer);
        }
        tutor_on_view();
        help_on_focus();
        AutocmdArgs args = {0};
        copy_text(args.pane, sizeof args.pane, app.focused_buffer);
        queue_events ? config_emit_later("window_changed", &args) : config_emit_with("window_changed", &args);
    }
    bufferplugin_update();
}

// Whether a view has the focus where Rex's last word is: not while a focus request of ours is unanswered, nor in a view
// from before the last answered one. (Then the focus shown here stays, if its tab and pane are still there.)
static bool view_focus_is_old(const Json *view)
{
    return app.focus_pending > 0 || json_get_int(view, "revision", INT64_MAX, 0, INT64_MAX) < app.focus_revision;
}

// what the layout on screen is made of, in one number: the same after a view that changed nothing in it
static u64 view_layout_hash(void)
{
    u64 hash = 14695981039346656037ull; // (FNV-1a)
#define VIEW_HASH(value) hash = (hash ^ (u64)(value)) * 1099511628211ull
    for (const char *c = app.active_tab; *c; c++)
    {
        VIEW_HASH(*c);
    }
    VIEW_HASH(app.top), VIEW_HASH(app.height), VIEW_HASH(app.cols), VIEW_HASH(app.zoomed);
    VIEW_HASH(app.float_count), VIEW_HASH(app.divider_count);
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *p = app.panes[i];
        if (!p->in_other_tab)
        {
            VIEW_HASH(p->gen), VIEW_HASH(p->x), VIEW_HASH(p->y), VIEW_HASH(p->w), VIEW_HASH(p->h), VIEW_HASH(p->z);
        }
    }
    for (s32 i = 0; i < app.divider_count; i++)
    {
        const Divider *d = &app.divs[i];
        VIEW_HASH(d->x), VIEW_HASH(d->y), VIEW_HASH(d->len), VIEW_HASH(d->vertical), VIEW_HASH(d->z);
    }
#undef VIEW_HASH
    return hash;
}

static void view_apply(Json *view)
{
    u64 layout_before = view_layout_hash();
    view_emit_opened_closed(app.view, view);
    json_free(app.view);
    app.view = view;
    views_set(view);
    title_forget(view);
    activity_forget_closed(view);
    char prev_win[96], prev_focus[96];
    copy_text(prev_win, sizeof prev_win, app.active_tab);
    copy_text(prev_focus, sizeof prev_focus, app.focused);
    copy_text(app.session_label, sizeof app.session_label, json_get_str(view, "label", ""));
    copy_text(app.active_tab, sizeof app.active_tab, json_get_str(view, "active_window_id", ""));
    const Json *tabs = json_get(view, "windows");
    app.tab_count = json_len(tabs);
    app.tabs = arena_push_array(view->arena, Tab, app.tab_count); // (they go with the view)
    s32 i = 0;
    app.focused[0] = 0;
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next, i++)
    {
        Tab *d = &app.tabs[i];
        copy_text(d->id, sizeof d->id, json_get_str(w, "window_id", ""));
        copy_text(d->label, sizeof d->label, json_get_str(w, "label", ""));
        copy_text(d->focused, sizeof d->focused, json_get_str(w, "focused_block_id", ""));
        title_ask_names(view_buffer_of(d->focused)); // (every tab's name, not only the one on screen)
        if (!strcmp(d->id, app.active_tab))
        {
            copy_text(app.focused, sizeof app.focused, d->focused);
        }
    }
    if (!app.active_tab[0] && app.tab_count)
    {
        copy_text(app.active_tab, sizeof app.active_tab, app.tabs[0].id);
        copy_text(app.focused, sizeof app.focused, app.tabs[0].focused);
    }
    if (prev_focus[0] && view_focus_is_old(view) &&
        (strcmp(app.focused, prev_focus) || strcmp(app.active_tab, prev_win)))
    {
        app.focus_unsure = app.focus_pending > 0;
        for (i = 0; i < app.tab_count; i++)
        {
            if (!strcmp(app.tabs[i].id, prev_win) && view_tab_has_block(view_tab_json(prev_win), prev_focus))
            {
                copy_text(app.tabs[i].focused, sizeof app.tabs[i].focused, prev_focus);
                copy_text(app.active_tab, sizeof app.active_tab, prev_win);
                copy_text(app.focused, sizeof app.focused, prev_focus);
            }
        }
    }
    if (prev_win[0] && strcmp(prev_win, app.active_tab))
    {
        copy_text(app.previous_tab, sizeof app.previous_tab, prev_win);
    }
    picker_refresh("tabs"); // (an open :tabs follows the tabs)
    if (!app.tab_count)
    {
        if (hidden_recent())
        { // (the last visible pane ended by itself: a hidden one, in a tab)
            if (!app.hidden_coming)
            {
                app.hidden_coming = true;
                pane_to_new_tab(hidden_recent(), "", NULL);
            }
        }
        else if (app.had_windows)
        { // the last tab closed: the session is over
            session_gone();
            return;
        }
        else if (!app.made_window)
        { // an empty session: give it a shell
            app.made_window = true;
            command_run("tabnew");
        }
    }
    else
    {
        app.had_windows = true, app.hidden_coming = false;
    }
    bool redraw = app.layout_dirty;
    view_relayout();
    // (most views change nothing on screen: Rex's word on a focus already moved here, a name. A float's frame has
    // names)
    app.layout_dirty = redraw || app.float_count || view_layout_hash() != layout_before;
    app.bar_dirty = true;
    view_focus_moved(prev_win, prev_focus, false);
    views_repair();
}

static void view_on_reply(void *context, const Json *payload, const Json *error);

// how long a focus, tab or session change takes, stage by stage, in the log ("switch: view +4.0ms"), until the frame
// that shows it (or 3 s, for one that never does)
static void view_switch_note(const char *stage)
{
    if (!app.switch_at)
    {
        return;
    }
    f64 elapsed = time_now_ms() - app.switch_at;
    if (elapsed > 3000)
    {
        app.switch_at = 0;
        return;
    }
    LOG("switch: %s +%.1fms", stage, elapsed);
    if (!strcmp(stage, "view") || !strcmp(stage, "snapshot") || !strcmp(stage, "here"))
    {
        app.switch_shown = true; // (the next frame shows it)
    }
    else if (!strcmp(stage, "drawn"))
    {
        app.switch_shown = false, app.switch_at = 0;
    }
}

static void view_request_now(void)
{
    app.view_run++, app.view_again = false;
    hidden_request(); // (first: a pane that left the view is known as hidden by then)
    Buffer b = {0};
    session_payload(&b, app.session_id);
    app.view_pending =
        !rex_call_with(&app.rex, "session.view", (char *)b.p, view_on_reply, NULL, &app.view_run, sizeof app.view_run);
    buffer_free(&b);
}

static void view_change_begin(void)
{
    app.view_changes++;
    if (!app.view_change_count)
    {
        app.view_run++;          // (a view asked for before is from before)
        app.view_pending = true; // (events ask for none meanwhile)
    }
}

static void view_change_end(void)
{
    if (!--app.view_changes && !app.view_change_count)
    {
        view_request_now();
    }
}

static void view_on_changed(void *context, const Json *payload, const Json *error)
{
    if (*(u32 *)context != app.view_run)
    {
        return; // (of a session left, or the connection before)
    }
    if (error)
    {
        notify(true, "%s", json_get_str(error, "message", "?"));
    }
    if (!--app.view_change_count && !app.view_changes)
    {
        view_request_now();
    }
}

static void view_request(void)
{
    if (app.view_pending)
    {
        app.view_again = true;
        return;
    }
    view_request_now();
}

static void view_on_reply(void *context, const Json *payload, const Json *error)
{
    if (*(u32 *)context != app.view_run)
    {
        return; // (from before a change made since, or of a session left)
    }
    app.view_pending = false;
    if (error)
    {
        if (!strcmp(json_get_str(error, "code", ""), "session_not_found"))
        {
            session_gone();
        }
    }
    else if (payload && payload->type == J_OBJ && !strcmp(json_get_str(payload, "session_id", ""), app.session_id))
    {
        view_switch_note("view");
        view_apply(json_clone(payload));
    }
    if (app.view_again)
    {
        app.view_again = false;
        view_request();
    }
}

// ---------------------------------------------------------------------------
// focusing: here at once, and in Rex

static void view_on_focused(void *context, const Json *payload, const Json *error)
{
    if (*(u32 *)context != app.focus_run)
    {
        return; // (of a session left since)
    }
    app.focus_pending--;
    if (error)
    {
        LOG("focus: %s", json_get_str(error, "message", "?"));
        app.focus_unsure = true;
    }
    app.focus_revision = MAX(app.focus_revision, json_get_int(payload, "revision", 0, 0, INT64_MAX));
    if (!app.focus_pending && app.focus_unsure)
    { // (Rex didn't do it, or another client moved the focus meanwhile: as Rex has it)
        app.focus_unsure = false;
        view_request();
    }
}

static void view_focus_forget(void)
{
    app.focus_run++; // (replies to them may still come)
    app.focus_pending = 0, app.focus_revision = 0, app.focus_unsure = false;
}

// a tab with a layer that isn't its layout: a floating pane (its focus can raise it or end its zoom, as Rex decides)
static bool view_tab_has_floats(const Json *tab)
{
    const Json *layers = json_get(tab, "layers");
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        if (strcmp(json_get_str(l, "kind", ""), "tiled"))
        {
            return true;
        }
    }
    return false;
}

static void view_focus(const char *window_id, const char *block_id)
{
    // where it goes, if what Rex will do is only that: no zoom to end, no floating pane
    Tab *tab = NULL;
    for (s32 i = 0; i < app.tab_count && !tab; i++)
    {
        Tab *at = &app.tabs[i];
        bool here = block_id ? view_tab_has_block(view_tab_json(at->id), block_id) : !strcmp(at->id, window_id);
        tab = here ? at : NULL;
    }
    const Json *tab_json = tab ? view_tab_json(tab->id) : NULL;
    bool same_pane = tab && (!block_id || !strcmp(tab->focused, block_id));
    bool known = tab && tab->focused[0] && app.focused[0] &&
                 (same_pane || (!view_zoomed_block(tab_json) && !view_tab_has_floats(tab_json)));
    Buffer b = {0};
    buffer_append_text(&b, block_id ? "\"block_id\":" : "\"window_id\":");
    json_quote_str(&b, block_id ? block_id : window_id);
    const char *method = block_id ? "session.focus_block" : "session.focus_window";
    if (!known)
    {
        session_call(method, (char *)b.p);
    }
    else if (!session_call_with(method, (char *)b.p, view_on_focused, &app.focus_run, sizeof app.focus_run))
    {
        app.focus_pending++;
        char left_tab[96], left_block[96];
        copy_text(left_tab, sizeof left_tab, app.active_tab);
        copy_text(left_block, sizeof left_block, app.focused);
        if (block_id)
        {
            copy_text(tab->focused, sizeof tab->focused, block_id);
        }
        copy_text(app.active_tab, sizeof app.active_tab, tab->id);
        copy_text(app.focused, sizeof app.focused, tab->focused);
        view_switch_note("here");
        if (strcmp(left_tab, app.active_tab))
        {
            copy_text(app.previous_tab, sizeof app.previous_tab, left_tab);
            view_relayout();
        }
        if (strcmp(left_tab, app.active_tab) || strcmp(left_block, app.focused))
        {
            view_focus_moved(left_tab, left_block, true);
        }
    }
    buffer_free(&b);
}

// the layout's panes in order (a split's first side, then its second)
static void view_blocks_in_order(const Json *node, const char **ids, s32 *count, s32 capacity, s32 depth)
{
    if (!node || depth > 64)
    {
        return;
    }
    const char *id = json_get_str(node, "block_id", NULL);
    if (id && *count < capacity)
    {
        ids[(*count)++] = id;
        return;
    }
    const Json *split = json_get(node, "split");
    view_blocks_in_order(json_get(split, "before"), ids, count, capacity, depth + 1);
    view_blocks_in_order(json_get(split, "after"), ids, count, capacity, depth + 1);
}

static const char *view_block_after(s32 steps)
{
    const Json *tab = view_active_tab_json();
    if (!tab || view_tab_has_floats(tab) || view_zoomed_block(tab))
    {
        return NULL;
    }
    const char *ids[256];
    s32 count = 0;
    const Json *layers = json_get(tab, "layers");
    view_blocks_in_order(json_get(layers ? layers->child : NULL, "layout"), ids, &count, (s32)array_count(ids), 0);
    for (s32 i = 0; i < count && count < (s32)array_count(ids); i++)
    {
        if (!strcmp(ids[i], app.focused))
        {
            return ids[((i + steps) % count + count) % count];
        }
    }
    return NULL;
}
