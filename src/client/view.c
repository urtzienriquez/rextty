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
    Pane *p = pane_by_id(id);
    if (!p)
    {
        p = pane_new(id);
        p->gen = ++app.next_gen;
        if (!activity_get(id))
        {
            pane_block_method_with(id, "process", "{}", title_on_process, id,
                                   strlen(id) + 1); // (its program and directory)
        }
        *arena_array_push(app_arena(), app.panes, app.pane_count, app.pane_capacity) = p;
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
    f64 ratio = json_get_num(sp, "ratio", 0.5);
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

static const char *view_active_tab_id(void)
{
    return app.active_tab;
}

static const Json *view_active_tab_json(void)
{
    const Json *tabs = json_get(app.view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        if (!strcmp(json_get_str(w, "window_id", ""), app.active_tab))
        {
            return w;
        }
    }
    return tabs ? tabs->child : NULL;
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
        const Json *layers = json_get(w, "layers");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
            {
                if (!strcmp(json_get_str(b, "block_id", ""), block_id))
                {
                    return view_label_of(b);
                }
            }
        }
    }
    return NULL;
}

// a block is in a layer of the tab that is shown (not minimized)
static bool view_block_is_shown(const Json *tab, const char *block_id)
{
    const Json *layers = json_get(tab, "layers");
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        if (!strcmp(json_get_str(l, "state", "normal"), "minimized"))
        {
            continue;
        }
        const Json *blocks = json_get(l, "blocks");
        for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
        {
            if (!strcmp(json_get_str(b, "block_id", ""), block_id))
            {
                return true;
            }
        }
    }
    return false;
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
        bool zoom_floats = false; // a zoomed block in a float fills the tab, alone
        for (const Json *l = layers ? layers->child : NULL; zoomed && l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
            {
                if (!strcmp(json_get_str(b, "block_id", ""), zoomed) &&
                    strcmp(json_get_str(l, "kind", ""), "tiled") != 0)
                {
                    zoom_floats = true;
                }
            }
        }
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
                copy_text(f->layer_id, sizeof f->layer_id, json_get_str(l, "layer_id", ""));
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
            normal_pane_gone(app.panes[i]), mark_pane_gone(app.panes[i]), pane_free(app.panes[i]);
        }
    }
    app.pane_count = k;
    pane_own_blocks();
    f64 now = time_now_ms();
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *p = app.panes[i];
        if (p->state == PANE_CLOSED && !p->exited && !p->ticket_pending && now >= p->retry_at)
        {
            pane_request_ticket(p);
        }
        pane_send_resize(p); // (a new pane, or a border moved: its size at once; nothing if it is the one asked)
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
    paneplugin_update(); // (the panetype is the program's)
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

// learn the program running in each tab (for their titles)
static void title_fetch_names(void)
{
    for (s32 i = 0; i < app.tab_count; i++)
    {
        const char *id = app.tabs[i].focused;
        if (id[0] && !title_get(id))
        {
            title_set(id, ""); // (asked: don't ask again)
            pane_block_method_with(id, "process", "{}", title_on_process, id, strlen(id) + 1);
        }
    }
}

static void view_new_tab_default(void)
{
    command_run("tabnew");
}

static bool view_has_block(const Json *view, const char *id)
{
    const Json *tabs = json_get(view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        const Json *layers = json_get(w, "layers");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
            {
                if (!strcmp(json_get_str(b, "block_id", ""), id))
                {
                    return true;
                }
            }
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
        if (view_has_block(view, app.titles[i].block_id))
        {
            app.titles[k++] = app.titles[i];
        }
    }
    app.title_count = k;
}

// The panes a new view of the same session has that the old one hadn't, and those it lost: pane_opened and
// pane_closed (queued: they run once the new view is in).
static void view_emit_opened_closed(const Json *old_view, const Json *new_view)
{
    if (!old_view || strcmp(json_get_str(old_view, "session_id", ""), json_get_str(new_view, "session_id", "")) != 0)
    {
        return; // (another session, or the first view: nothing opened, it was there)
    }
    const Json *views[2] = {new_view, old_view};
    const char *events[2] = {"pane_opened", "pane_closed"};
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
                    if (!view_has_block(views[1 - k], block_id))
                    {
                        AutocmdArgs args = {0};
                        copy_text(args.pane, sizeof args.pane, block_id);
                        copy_text(args.tab, sizeof args.tab, json_get_str(w, "window_id", ""));
                        config_emit_later(events[k], &args);
                    }
                }
            }
        }
    }
}

static void view_apply(Json *view)
{
    view_emit_opened_closed(app.view, view);
    json_free(app.view);
    app.view = view;
    title_forget(view);
    activity_forget_closed(view);
    char prev_win[96], prev_focus[96];
    copy_text(prev_win, sizeof prev_win, app.active_tab);
    copy_text(prev_focus, sizeof prev_focus, app.focused);
    copy_text(app.session_label, sizeof app.session_label, json_get_str(view, "label", ""));
    copy_text(app.active_tab, sizeof app.active_tab, json_get_str(view, "active_window_id", ""));
    if (prev_win[0] && strcmp(prev_win, app.active_tab))
    {
        copy_text(app.previous_tab, sizeof app.previous_tab, prev_win);
    }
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
        title_ask_names(d->focused); // (every tab's name, not only the one on screen)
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
    picker_refresh("tabs"); // (an open :tabs follows the tabs)
    if (!app.tab_count)
    {
        if (app.had_windows)
        { // the last tab closed: the session is over
            session_gone();
            return;
        }
        else if (!app.made_window)
        { // an empty session: give it a shell
            app.made_window = true;
            view_new_tab_default();
        }
    }
    else
    {
        app.had_windows = true;
    }
    view_relayout();
    title_fetch_names();
    activity_seen();
    app_title_mark_dirty();
    if (strcmp(prev_win, app.active_tab))
    {
        AutocmdArgs args = {0};
        copy_text(args.tab, sizeof args.tab, app.active_tab);
        config_emit_with("tab_changed", &args);
    }
    if (strcmp(prev_focus, app.focused))
    {
        if (prev_focus[0])
        {
            jump_focus_left(prev_focus);
            copy_text(app.previous_focused, sizeof app.previous_focused, prev_focus);
        }
        tutor_on_view();
        help_on_focus();
        AutocmdArgs args = {0};
        copy_text(args.pane, sizeof args.pane, app.focused);
        config_emit_with("pane_changed", &args);
    }
    paneplugin_update();
}

static void view_on_reply(void *context, const Json *payload, const Json *error);

// how long a focus or tab change takes, stage by stage, in the log ("switch: view +40ms"); notes stop 3s after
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
    LOG("switch: %s +%.0fms", stage, elapsed);
    if (!strcmp(stage, "view") || !strcmp(stage, "snapshot"))
    {
        app.switch_shown = true; // (the next frame shows it)
    }
    else if (!strcmp(stage, "drawn"))
    {
        app.switch_shown = false;
    }
}

static void view_request(void)
{
    if (app.view_pending)
    {
        app.view_again = true;
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, app.session_id);
    buffer_append_byte(&b, '}');
    if (!rex_call(&app.rex, "session.view", (char *)b.p, view_on_reply, NULL))
    {
        app.view_pending = true;
    }
    buffer_free(&b);
}

static void view_on_reply(void *context, const Json *payload, const Json *error)
{
    (void)context;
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
