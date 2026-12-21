// Commands that arrange panes and tabs: moving them, floating panes, balancing the splits, and sending keys or
// scrolling.

static s32 pane_direction(const char *d)
{ // 0 left 1 down 2 up 3 right, -1 none
    static const char *const dirs[] = {"left", "down", "up", "right"};
    for (s32 i = 0; d && i < 4; i++)
    {
        if (!strcmp(d, dirs[i]) || (d[0] == "hjkl"[i] && !d[1]))
        {
            return i;
        }
    }
    return -1;
}

// how much of its edge p shares with q, q beside it that way (0: q isn't)
static s32 pane_shared_edge(const Pane *p, const Pane *q, s32 dir)
{
    if (q == p || q->z != 0 || q->w <= 0 || q->h <= 0) // (only the tiled layout's panes that are shown)
    {
        return 0;
    }
    bool beside;
    s32 shared;
    if (dir == 0 || dir == 3)
    {
        beside = dir == 0 ? q->x + q->w + 1 == p->x : p->x + p->w + 1 == q->x;
        shared = MIN(p->y + p->h, q->y + q->h) - MAX(p->y, q->y);
    }
    else
    {
        beside = dir == 2 ? q->y + q->h + 1 == p->y : p->y + p->h + 1 == q->y;
        shared = MIN(p->x + p->w, q->x + q->w) - MAX(p->x, q->x);
    }
    return beside ? MAX(shared, 0) : 0;
}

// the pane next to p that way (sharing the most of its edge)
static Pane *pane_neighbour(Pane *p, s32 dir)
{
    Pane *best = NULL;
    s32 best_shared = 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        s32 shared = pane_shared_edge(p, app.panes[i], dir);
        if (shared > best_shared)
        {
            best = app.panes[i], best_shared = shared;
        }
    }
    return best;
}

static Pane *pane_to_focus(Pane *p, s32 dir)
{
    Pane *best = NULL;
    s32 count = 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *q = app.panes[i];
        if (pane_shared_edge(p, q, dir))
        {
            count++;
            best = !best || q->focus_order > best->focus_order ? q : best;
        }
    }
    return count > 1 && !best->focus_order ? NULL : best; // (none focused since rextty attached: Rex knows)
}

static s32 command_paneswap(Args *a)
{
    s32 d = pane_direction(a->argc > 1 ? a->argv[1] : NULL);
    if (d < 0)
    {
        fail("paneswap: left, down, up or right");
        return -1;
    }
    Pane *p = pane_focused(), *q = p ? pane_neighbour(p, d) : NULL;
    if (!q)
    {
        return 0;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, p->block_id);
    json_kv(&b, "other_block_id", q->block_id);
    session_call("session.swap_blocks", (char *)b.p);
    buffer_free(&b);
    return 0;
}

// a picker whose choices are kept until it answers (in their own arena)
static struct
{
    Arena *arena;
    char **ids;
    char **lines;
    s32 count, id_capacity, line_capacity;
} choice;

static void choice_free(void)
{
    arena_release(choice.arena);
    memset(&choice, 0, sizeof choice);
}

// a new list: close any picker first (its callback frees the list it has)
static void choice_begin(void)
{
    picker_close();
    choice_free();
    choice.arena = arena_create(16 * 1024);
}

static void choice_add(const char *id, const char *line)
{
    s32 count = choice.count;
    *arena_array_push(choice.arena, choice.ids, count, choice.id_capacity) = arena_copy_text(choice.arena, id);
    *arena_array_push(choice.arena, choice.lines, choice.count, choice.line_capacity) =
        arena_copy_text(choice.arena, line);
}

static s32 choice_open(const char *prompt, SelectDone done, const char *refresh)
{
    if (!choice.count)
    {
        choice_free();
        fail("nothing to choose");
        return -1;
    }
    PickerOptions picker_options = {.prompt = prompt, .refresh = refresh};
    if (ui_select_with((const char **)choice.lines, choice.count, &picker_options, done, NULL, 0))
    {
        choice_free();
        return -1;
    }
    return 0;
}

static void pane_move_to(const char *window_id)
{
    const Json *w = view_tab_json(window_id);
    const char *anchor = json_get_str(w, "focused_block_id", NULL);
    if (!anchor || !app.focused[0])
    {
        notify(true, "panetotab: that tab has no pane to go beside");
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, app.focused);
    json_kv(&b, "anchor_block_id", anchor);
    buffer_append_text(&b, ",\"direction\":\"horizontal\",\"side\":\"after\"");
    session_call("session.move_block", (char *)b.p);
    buffer_free(&b);
}

static void pane_on_pick_tab(void *context, s32 idx, const char *query)
{
    if (idx >= 0 && idx < choice.count)
    {
        pane_move_to(choice.ids[idx]);
    }
    choice_free();
}

typedef struct
{
    char block_id[96];   // the pane
    char before_tab[96]; // the tab the new one goes before ("": last)
} PaneToNewTab;

// a pane taken into a new tab: Rex makes a tab only with new panes, so it has one that waits (cat), the pane goes
// beside it, and that one closes
static void pane_on_new_tab(void *context, const Json *payload, const Json *error)
{
    const PaneToNewTab *move = context;
    const Json *blocks = error ? NULL : json_get(payload, "block_ids");
    const char *waiting = blocks && blocks->child && blocks->child->type == J_STR ? blocks->child->s : NULL;
    const char *tab = error ? NULL : json_get_str(payload, "window_id", NULL);
    if (!waiting || !tab)
    {
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, move->block_id);
    json_kv(&b, "anchor_block_id", waiting);
    buffer_append_text(&b, ",\"direction\":\"horizontal\",\"side\":\"after\"");
    session_call("session.move_block", (char *)b.p);
    b.len = 0;
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, waiting);
    session_call("block.close", (char *)b.p);
    if (move->before_tab[0])
    {
        b.len = 0;
        buffer_append_text(&b, "\"window_id\":");
        json_quote_str(&b, tab);
        json_kv(&b, "before_window_id", move->before_tab);
        session_call("session.move_window", (char *)b.p);
    }
    buffer_free(&b);
    pane_focus_block(move->block_id);
}

// :panetotab: choose a tab to move the pane to; :panetotab new: to a new tab, after this one (Neovim's <C-w>T)
static s32 command_panetotab(Args *a)
{
    if (command_arg(a, 1) && !strcmp(command_arg(a, 1), "new"))
    {
        if (!app.focused[0] || pane_count_in_tab() < 2)
        {
            fail("panetotab: the pane is alone in its tab");
            return -1;
        }
        PaneToNewTab move = {0};
        copy_text(move.block_id, sizeof move.block_id, app.focused);
        s32 current = tab_current_index();
        if (current + 1 < app.tab_count)
        {
            copy_text(move.before_tab, sizeof move.before_tab, app.tabs[current + 1].id);
        }
        session_call_with("session.new_window",
                          "\"focus\":true,\"layout\":{\"block\":{\"flavor\":\"" SHELL_FLAVOR
                          "\",\"options\":{\"shell\":\"none\",\"login\":false,\"command\":[\"cat\"]}}}",
                          pane_on_new_tab, &move, sizeof move);
        return 0;
    }
    choice_begin();
    for (s32 i = 0; i < app.tab_count; i++)
    {
        if (!strcmp(app.tabs[i].id, app.active_tab))
        {
            continue;
        }
        char name[160], line[200];
        snprintf(line, sizeof line, "%d: %s", i + app.opt.tab_base_index, tab_name(&app.tabs[i], name, sizeof name));
        choice_add(app.tabs[i].id, line);
    }
    if (!choice.count)
    {
        choice_free();
        fail("panetotab: no other tab");
        return -1;
    }
    return choice_open("move the pane to tab ", pane_on_pick_tab, NULL);
}

// :tabmove N (or :Ntabmove): after tab N (one before the first: first); +N, -N: N places on or back;
// $ or nothing: last, as Neovim's; backward and forward: one place
static s32 command_tabmove(Args *a)
{
    s32 current = tab_current_index(), last = app.tab_count - 1, to;
    if (current < 0)
    {
        return 0;
    }
    char count[16], *end;
    const char *word = command_arg_or_count(a, 1, count, sizeof count);
    if (!word || !strcmp(word, "$"))
    {
        to = last;
    }
    else if (!strcmp(word, "backward") || !strcmp(word, "forward"))
    {
        to = MAX(MIN(current + (word[0] == 'f' ? 1 : -1), last), 0);
    }
    else if (*word == '+' || *word == '-')
    {
        s64 steps = word[1] ? strtol(word + 1, &end, 10) : 1;
        if ((word[1] && *end) || steps < 0)
        {
            fail("tabmove: N, +N, -N, $, backward or forward");
            return -1;
        }
        steps = MIN(steps, app.tab_count);
        to = (s32)MAX(MIN(current + (*word == '+' ? steps : -steps), last), 0);
    }
    else
    {
        s64 after = strtol(word, &end, 10) - app.opt.tab_base_index; // (the index of the tab it goes after)
        if (end == word || *end || after > last)
        {
            fail("tabmove: N, +N, -N, $, backward or forward");
            return -1;
        }
        after = MAX(after, -1);
        to = (s32)(after < current ? after + 1 : after); // (the tabs after it move back a place when it leaves)
    }
    if (to == current)
    {
        return 0;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"window_id\":");
    json_quote_str(&b, app.active_tab);
    if (to < current)
    {
        json_kv(&b, "before_window_id", app.tabs[to].id);
    }
    else if (to < last)
    {
        json_kv(&b, "before_window_id", app.tabs[to + 1].id);
    }
    session_call("session.move_window", (char *)b.p);
    buffer_free(&b);
    return 0;
}

static void tabs_on_pick(void *context, s32 index, const char *query)
{
    if (index >= 0 && index < choice.count)
    {
        tab_focus_id(choice.ids[index]);
    }
    choice_free();
}

// the session's tabs, to go to one, as Neovim's :tabs lists them. A row: "2 %  name  🔕 •" (% the tab shown, # the
// one before it, then muted and unread)
static s32 command_tabs(Args *a)
{
    choice_begin();
    for (s32 i = 0; i < app.tab_count; i++)
    {
        const Tab *tab = &app.tabs[i];
        char name[160], line[300], progress[24];
        activity_tab_progress(tab->id, progress, sizeof progress);
        snprintf(line, sizeof line, "%d %c  %s%s%s%s%s", i + app.opt.tab_base_index,
                 !strcmp(tab->id, app.active_tab)     ? '%'
                 : !strcmp(tab->id, app.previous_tab) ? '#'
                                                      : ' ',
                 tab_name(tab, name, sizeof name), *progress ? "  " : "", progress,
                 activity_tab_is_muted(tab->id) ? "  " DRAW_ICON_MUTED : "",
                 activity_tab_is_unread(tab->id) ? "  •" : "");
        choice_add(tab->id, line);
    }
    return choice_open("go to tab ", tabs_on_pick, "tabs");
}

static void pane_transfer_to(const char *session_id)
{
    Buffer b = {0};
    buffer_append_text(&b, "\"window_id\":");
    json_quote_str(&b, app.active_tab);
    json_kv(&b, "to_session_id", session_id);
    session_call("session.transfer_window", (char *)b.p);
    buffer_free(&b);
}

static void pane_on_pick_session(void *context, s32 idx, const char *query)
{
    if (idx >= 0 && idx < choice.count)
    {
        pane_transfer_to(choice.ids[idx]);
        notify(false, "moved the tab to %s", choice.lines[idx]);
    }
    choice_free();
}

static s32 command_tabtosession(Args *a)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 n = session_list(scratch.arena, &v);
    if (n <= 1)
    {
        scratch_end(scratch);
        fail("no other session");
        return -1;
    }
    const char *which = a->argc > 1 ? a->rest : NULL;
    s32 cur = 0;
    while (cur < n && strcmp(v[cur].id, app.session_id) != 0)
    {
        cur++;
    }
    bool next = which && (!strcmp(which, "next") || !strcmp(which, "+"));
    if (next || (which && (!strcmp(which, "previous") || !strcmp(which, "-"))))
    {
        s32 t = ((cur + (next ? 1 : -1)) % n + n) % n;
        pane_transfer_to(v[t].id);
        notify(false, "moved the tab to %s", v[t].label);
    }
    else if (which)
    {
        s32 t = -1;
        for (s32 i = 0; i < n; i++)
        {
            if (!strcmp(v[i].label, which) || !strcmp(v[i].id, which))
            {
                t = i;
            }
        }
        if (t < 0 || t == cur)
        {
            fail("no other session %s", which);
            scratch_end(scratch);
            return -1;
        }
        pane_transfer_to(v[t].id);
    }
    else
    {
        choice_begin();
        for (s32 i = 0; i < n; i++)
        {
            if (i != cur)
            {
                choice_add(v[i].id, v[i].label);
            }
        }
        choice_open("move the tab to session ", pane_on_pick_session, NULL);
    }
    scratch_end(scratch);
    return 0;
}

// ---------------------------------------------------------------------------
// floating panes

static s32 command_panefloat(Args *a)
{
    if (!app.focused[0])
    {
        return 0;
    }
    const Json *l = view_layer_of(app.focused);
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, app.focused);
    if (l && !strcmp(json_get_str(l, "kind", ""), "floating"))
    { // back into the layout
        const Json *t = view_tiled_layer();
        const Json *blocks = json_get(t, "blocks");
        const char *anchor = blocks && blocks->child ? json_get_str(blocks->child, "block_id", NULL) : NULL;
        if (!anchor)
        {
            buffer_free(&b);
            fail("the tab has no tiled pane to go beside");
            return -1;
        }
        json_kv(&b, "anchor_block_id", anchor);
        buffer_append_text(&b, ",\"direction\":\"horizontal\",\"side\":\"after\"");
        session_call("session.move_block", (char *)b.p);
    }
    else
    {
        buffer_append_text(&b, ",\"bounds\":[0.1,0.1,0.8,0.8]");
        session_call("session.float_block", (char *)b.p);
    }
    buffer_free(&b);
    return 0;
}

static s32 command_floatnew(Args *a)
{
    shell_new("session.new_layer", "\"bounds\":[0.1,0.08,0.8,0.84],\"focus\":true", a->rest, NULL);
    return 0;
}

// the floating layer of the focused pane, or NULL (and fail, naming the command)
static const Json *float_focused(const char *command)
{
    const Json *layer = app.focused[0] ? view_layer_of(app.focused) : NULL;
    if (!layer || strcmp(json_get_str(layer, "kind", ""), "floating") != 0)
    {
        fail("%s: the pane isn't floating (:floats lists the floats)", command);
        return NULL;
    }
    return layer;
}

// a float's place and size, as fractions of the tab's: x, y, w, h
static void float_bounds(const Json *layer, f64 bounds[4])
{
    const Json *b = json_get(layer, "bounds");
    bounds[0] = 0.1, bounds[1] = 0.1, bounds[2] = 0.8, bounds[3] = 0.8;
    if (b && b->type == J_ARR && json_len(b) == 4)
    {
        s32 i = 0;
        for (const Json *c = b->child; c; c = c->next)
        {
            bounds[i++] = c->n;
        }
    }
}

// a float moved (move) or its right and bottom edges (resize) by cells in the direction the arguments name
static s32 float_change(Args *a, bool resize)
{
    const char *command = resize ? "floatresize" : "floatmove";
    const Json *layer = float_focused(command);
    s32 direction = layer ? command_direction_arg(a) : -1;
    if (direction < 0)
    {
        return -1;
    }
    s64 cells = command_arg(a, 2) ? strtol(command_arg(a, 2), NULL, 10) : app.opt.pane_resize_step;
    cells = cells > 0 ? MIN(cells, 10000) : app.opt.pane_resize_step;
    static const s32 dx[] = {-1, 0, 0, 1}, dy[] = {0, 1, -1, 0};
    f64 bounds[4];
    float_bounds(layer, bounds);
    f64 step_x = (f64)(dx[direction] * cells) / MAX(app.cols, 1),
        step_y = (f64)(dy[direction] * cells) / MAX(app.height, 1);
    if (resize)
    { // (as small as a float is drawn: 4 by 3 cells, its frame and a cell)
        bounds[2] = MAX(bounds[2] + step_x, 4.0 / MAX(app.cols, 1));
        bounds[3] = MAX(bounds[3] + step_y, 3.0 / MAX(app.height, 1));
        bounds[2] = MIN(bounds[2], 1 - bounds[0]), bounds[3] = MIN(bounds[3], 1 - bounds[1]);
    }
    else
    { // (Rex wants it inside the tab)
        bounds[0] = MAX(0, MIN(bounds[0] + step_x, 1 - bounds[2]));
        bounds[1] = MAX(0, MIN(bounds[1] + step_y, 1 - bounds[3]));
    }
    char extra[256];
    snprintf(extra, sizeof extra, "\"layer_id\":\"%s\",\"bounds\":[%.5f,%.5f,%.5f,%.5f]",
             json_get_str(layer, "layer_id", ""), bounds[0], bounds[1], bounds[2], bounds[3]);
    session_call("session.resize_layer", extra);
    return 0;
}

static s32 command_floatmove(Args *a)
{
    return float_change(a, false);
}

static s32 command_floatresize(Args *a)
{
    return float_change(a, true);
}

// the focused float, in front of the others or behind them (method), or closed
static s32 float_layer_call(const char *command, const char *method)
{
    const Json *layer = float_focused(command);
    if (!layer)
    {
        return -1;
    }
    char extra[160];
    snprintf(extra, sizeof extra, "\"layer_id\":\"%s\"", json_get_str(layer, "layer_id", ""));
    session_call(method, extra);
    return 0;
}

static s32 command_floatraise(Args *a)
{
    return float_layer_call("floatraise", "session.raise_layer");
}

static s32 command_floatlower(Args *a)
{
    return float_layer_call("floatlower", "session.lower_layer");
}

static s32 command_floatclose(Args *a)
{
    return float_layer_call("floatclose", "session.close_layer");
}

// the panes of the active tab that stay visible without the layer skip (NULL: with every layer shown)
static s32 float_visible_without(const Json *skip)
{
    const Json *layers = json_get(view_tab_json(view_active_tab_id()), "layers");
    s32 count = 0;
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        if (l != skip && strcmp(json_get_str(l, "state", "normal"), "minimized") != 0)
        {
            count += json_len(json_get(l, "blocks"));
        }
    }
    return count;
}

// a floating layer minimized or shown again (focus: raised and focused too, in one change)
static void float_set_state(const char *layer_id, bool minimized, bool focus)
{
    Buffer b = {0};
    buffer_append_text(&b, "\"layer_id\":");
    json_quote_str(&b, layer_id);
    buffer_append_text(&b, minimized ? ",\"state\":\"minimized\"" : ",\"state\":\"normal\"");
    if (focus)
    {
        buffer_append_text(&b, ",\"focus\":true");
    }
    session_call("session.set_layer_state", (char *)b.p);
    buffer_free(&b);
}

// a floating layer minimized, unless it holds the tab's last visible panes (Rex keeps one; it would refuse)
static s32 float_minimize(const Json *layer)
{
    if (!float_visible_without(layer))
    {
        fail("floatminimize: the tab's only visible panes");
        return -1;
    }
    float_set_state(json_get_str(layer, "layer_id", ""), true, false);
    return 0;
}

// minimize the focused float, or bring the minimized ones back; "all": minimize every float of the tab
static s32 command_floatminimize(Args *a)
{
    const char *which = command_arg(a, 1);
    const Json *layers = json_get(view_tab_json(view_active_tab_id()), "layers");
    if (which && strcmp(which, "all") != 0)
    {
        fail("floatminimize: all, or nothing (the focused float)");
        return -1;
    }
    if (which)
    {
        s32 tiled = 0, count = 0;
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            if (!strcmp(json_get_str(l, "kind", ""), "tiled"))
            {
                tiled += json_len(json_get(l, "blocks"));
            }
        }
        if (!tiled)
        {
            fail("floatminimize: the tab has no tiled pane to keep visible");
            return -1;
        }
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            if (strcmp(json_get_str(l, "kind", ""), "tiled") != 0 &&
                strcmp(json_get_str(l, "state", "normal"), "minimized") != 0)
            {
                float_set_state(json_get_str(l, "layer_id", ""), true, false);
                count++;
            }
        }
        if (!count)
        {
            notify(false, "no floating pane to minimize");
        }
        return 0;
    }
    const Json *focused = app.focused[0] ? view_layer_of(app.focused) : NULL;
    if (focused && !strcmp(json_get_str(focused, "kind", ""), "floating"))
    {
        return float_minimize(focused);
    }
    s32 count = 0;
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        if (!strcmp(json_get_str(l, "state", "normal"), "minimized"))
        {
            float_set_state(json_get_str(l, "layer_id", ""), false, true);
            count++;
        }
    }
    if (!count)
    {
        notify(false, "no floating pane to minimize or bring back");
    }
    return 0;
}

// :floats's list: the layers' ids, in the minibuffer's arena (released after done)
typedef struct
{
    char **layer_ids;
    s32 count;
} FloatList;

static void float_on_pick(void *context, s32 index, const char *query, const char *key)
{
    FloatList *list = context;
    if (index < 0 || index >= list->count)
    {
        return;
    }
    clear_error();
    const Json *layers = json_get(view_tab_json(view_active_tab_id()), "layers");
    const Json *layer = NULL; // (looked up again: the view may have changed while the list was open)
    for (const Json *l = layers ? layers->child : NULL; l && !layer; l = l->next)
    {
        layer = !strcmp(json_get_str(l, "layer_id", ""), list->layer_ids[index]) ? l : NULL;
    }
    if (!layer)
    {
        notify(true, "floats: that floating pane is gone");
        return;
    }
    if (key && !strcmp(key, "ctrl-x"))
    {
        if (!strcmp(json_get_str(layer, "state", "normal"), "minimized"))
        {
            notify(false, "already minimized");
        }
        else if (float_minimize(layer))
        {
            notify_failure(NULL);
        }
        return;
    }
    float_set_state(list->layer_ids[index], false, true);
}

// the active tab's floating panes, front first: enter brings one back and focuses it, ctrl-x minimizes it
static s32 command_floats(Args *a)
{
    const Json *layers = json_get(view_tab_json(view_active_tab_id()), "layers");
    Arena *arena = arena_create(4096);
    FloatList list = {0};
    s32 capacity = 0, descs_capacity = 0, descs_count = 0, names_capacity = 0, names_count = 0;
    char **names = NULL, **descs = NULL;
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    { // (back to front in the view: each goes first)
        if (!strcmp(json_get_str(l, "kind", ""), "tiled"))
        {
            continue;
        }
        const Json *blocks = json_get(l, "blocks");
        const char *first = blocks && blocks->child ? json_get_str(blocks->child, "block_id", "") : "";
        char name[200], title[160];
        s32 more = json_len(blocks) - 1;
        snprintf(name, sizeof name, more > 0 ? "%s +%d" : "%s", title_of_block(first, title, sizeof title), more);
        bool minimized = !strcmp(json_get_str(l, "state", "normal"), "minimized");
        *arena_array_push(arena, list.layer_ids, list.count, capacity) =
            arena_copy_text(arena, json_get_str(l, "layer_id", ""));
        *arena_array_push(arena, names, names_count, names_capacity) = arena_copy_text(arena, name);
        *arena_array_push(arena, descs, descs_count, descs_capacity) =
            arena_copy_text(arena, minimized ? "minimized, still running" : "shown");
    }
    if (!list.count)
    {
        arena_release(arena);
        notify(false, "no floating panes in this tab (:floatnew opens one)");
        return 0;
    }
    for (s32 i = 0; i < list.count / 2; i++)
    { // (front first)
        s32 j = list.count - 1 - i;
        char *swap = list.layer_ids[i];
        list.layer_ids[i] = list.layer_ids[j], list.layer_ids[j] = swap;
        swap = names[i], names[i] = names[j], names[j] = swap;
        swap = descs[i], descs[i] = descs[j], descs[j] = swap;
    }
    PickerOptions picker_options = {.prompt = "float ",
                                    .hint = "enter brings it back · ctrl-x minimizes",
                                    .keys = "ctrl-x",
                                    .keep_order = true,
                                    .arena = arena};
    return picker_open_desc((const char *const *)names, (const char *const *)descs, list.count, &picker_options,
                            float_on_pick, &list, sizeof list);
}

// a pane named, or given back the name Rex makes for it (an empty name)
static void pane_rename(const char *block_id, const char *name)
{
    Buffer b = {0};
    buffer_append_text(&b, "\"label\":");
    json_quote_str(&b, name);
    json_kv(&b, "block_id", block_id);
    session_call("session.set_block_label", (char *)b.p);
    buffer_free(&b);
}

static void pane_on_rename(void *context, const char *text)
{
    if (text)
    {
        pane_rename((const char *)context, text);
    }
}

// name the focused pane: its name shows in its border, its tab's name and the lists; none asks (empty gives back
// Rex's)
static s32 command_panerename(Args *a)
{
    if (!app.focused[0])
    {
        fail("panerename: no pane");
        return -1;
    }
    if (a->rest && *a->rest)
    {
        pane_rename(app.focused, a->rest);
        return 0;
    }
    const char *label = view_block_label(app.focused);
    prompt_open("rename pane (empty: its own name): ", label ? label : "", false, pane_on_rename, app.focused,
                strlen(app.focused) + 1);
    return 0;
}

static void panes_on_pick(void *context, s32 index, const char *query)
{
    if (index >= 0 && index < choice.count)
    {
        char *separator = strchr(choice.ids[index], ' '); // "session block"
        if (separator)
        {
            *separator = 0;
            navigation_defer_switch(choice.ids[index], separator + 1);
        }
    }
    choice_free();
}

// A pane's marks, as Neovim's :ls marks its buffers: % focused, # focused before it, a shown or h in a tab out of
// sight, R its program running or F finished, > its shell at its prompt.
static void panes_flags(const PaneInfo *info, char *out, u64 size)
{
    const Activity *activity = activity_get(info->block_id);
    const Pane *pane = pane_by_id(info->block_id);
    bool exited = (pane && pane->exited) || (activity && activity->exited);
    snprintf(out, size, "%c%c%c%c",
             !strcmp(info->block_id, app.focused)            ? '%'
             : !strcmp(info->block_id, app.previous_focused) ? '#'
                                                             : ' ',
             view_block_visible(info->block_id) ? 'a' : 'h', exited ? 'F' : 'R', pane && pane->at_prompt ? '>' : ' ');
}

// every pane of every session, to go to one: type its id, its session, tab or name, its program or its state
// ("claude", "blocked"). A row: "c7c819 %a R  session › 1 tab › name   program   state"
static s32 command_panes(Args *a)
{
    ArenaTemp scratch = scratch_begin(NULL);
    PaneInfo *items;
    s32 count = target_pane_list(scratch.arena, true, &items);
    if (count < 0)
    {
        scratch_end(scratch);
        return -1;
    }
    choice_begin();
    for (s32 i = 0; i < count; i++)
    {
        const PaneInfo *info = &items[i];
        // the pane's own name, else the title its program set (Claude Code's: its task); never Rex's made-up one
        const char *own = title_own(info->block_id), *title = title_get(info->block_id);
        const char *name = *info->name ? info->name : *own ? own : title && *title ? title : "";
        const Activity *activity = activity_get(info->block_id);
        const char *program = activity && activity->program[0] ? activity->program : title ? title : "";
        if (!strcmp(program, name))
        {
            program = ""; // (said once)
        }
        char flags[8], tab[200], id[200], line[700];
        panes_flags(info, flags, sizeof flags);
        snprintf(tab, sizeof tab, "%d%s%.100s", info->tab_index, *info->tab_name ? " " : "", info->tab_name);
        snprintf(id, sizeof id, "%s %s", info->session_id, info->block_id);
        snprintf(line, sizeof line, "%s %s  %.40s › %.110s%s%.80s   %.40s   %s", target_short_id(info->block_id), flags,
                 info->session_name, tab, *name ? " › " : "", name, program, activity_state_word(info->block_id));
        choice_add(id, line);
    }
    scratch_end(scratch);
    return choice_open("go to pane ", panes_on_pick, NULL);
}

// :pane TARGET, Neovim's :buffer: go to the pane, in any session
static s32 command_pane(Args *a)
{
    if (!a->rest || !*a->rest)
    {
        fail("pane: a pane's name or id (:panes lists them)");
        return -1;
    }
    PaneInfo info;
    if (target_pane(a->rest, &info))
    {
        return -1;
    }
    navigation_defer_switch(info.session_id, info.block_id);
    return 0;
}

static void ports_on_pick(void *context, s32 index, const char *query)
{
    if (index >= 0 && index < choice.count)
    {
        clear_error();
        if (link_open(choice.ids[index]))
        {
            notify_failure(NULL);
        }
    }
    choice_free();
}

// the program a process of a ports reply is (by its pid): its script, argv0, or name, the first there
static const char *ports_program(const Json *reply, f64 pid)
{
    const Json *processes = json_get(reply, "processes");
    for (const Json *process = processes ? processes->child : NULL; process; process = process->next)
    {
        if (json_get_num(process, "pid", -1) == pid)
        {
            const char *name = json_get_str(process, "script", NULL);
            name = name ? name : json_get_str(process, "argv0", NULL);
            return name ? name : json_get_str(process, "name", "?");
        }
    }
    return "";
}

// the TCP ports the programs in the tab's panes listen on (an agent's dev server): enter opens localhost:PORT
static s32 command_ports(Args *a)
{
    if (servers_refuse_remote())
    { // (a port there isn't one here: it needs a forward)
        return -1;
    }
    const Json *layers = json_get(view_tab_json(view_active_tab_id()), "layers");
    ArenaTemp scratch = scratch_begin(NULL);
    const char *block_ids[128], *requests[128];
    Json *replies[128];
    s32 pane_count = 0, unsupported = 0;
    for (s32 pass = 0; pass < 2; pass++)
    { // (the focused pane's first)
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b && pane_count < (s32)array_count(requests);
                 b = b->next)
            {
                const char *block_id = json_get_str(b, "block_id", "");
                if ((strcmp(block_id, app.focused) == 0) != (pass == 0))
                {
                    continue;
                }
                Buffer request = {.arena = scratch.arena};
                buffer_append_text(&request, "{\"method\":\"ports\",\"args\":{}");
                json_kv(&request, "session_id", app.session_id);
                json_kv(&request, "block_id", block_id);
                buffer_append_byte(&request, '}');
                block_ids[pane_count] = block_id;
                requests[pane_count++] = (char *)request.p;
            }
        }
    }
    rex_call_sync_many(&app.rex, "block.method", requests, pane_count, 2000, replies);
    choice_begin();
    for (s32 i = 0; i < pane_count; i++)
    { // (a pane that can't answer is left out)
        const Json *reply = replies[i];
        unsupported += !strcmp(json_get_str(reply, "status", ""), "unsupported");
        char name_buffer[160];
        const char *name = title_of_block(block_ids[i], name_buffer, sizeof name_buffer);
        s32 last_port = -1;
        const Json *ports = json_get(reply, "ports");
        for (const Json *port = ports ? ports->child : NULL; port; port = port->next)
        {
            s32 number = (s32)json_get_int(port, "port", 0, 0, 65535);
            if (strcmp(json_get_str(port, "protocol", "tcp"), "tcp") != 0 || number == last_port)
            {
                continue; // (sorted by port: 127.0.0.1 and ::1 of one port are one row)
            }
            last_port = number;
            char url[64], line[400];
            snprintf(url, sizeof url, "http://localhost:%d", number);
            snprintf(line, sizeof line, "%-6d %-16.40s %-18.60s %.120s", number, json_get_str(port, "address", ""),
                     ports_program(reply, json_get_num(port, "pid", -1)), name);
            choice_add(url, line);
        }
        json_free(replies[i]);
    }
    scratch_end(scratch);
    if (!choice.count)
    {
        choice_free();
        notify(false, pane_count && unsupported == pane_count ? "this Rex server can't list ports"
                                                              : "nothing listens on a port in this tab's panes");
        return 0;
    }
    return choice_open("open port ", ports_on_pick, "ports");
}

// ---------------------------------------------------------------------------
// clear and reset: Rex's terminal methods, on the focused pane or the one a target names

static s32 pane_terminal_call(Args *a, const char *command, const char *method)
{
    PaneInfo info = {0};
    if (a->rest && *a->rest)
    {
        if (target_pane(a->rest, &info))
        {
            return -1;
        }
    }
    else if (app.focused[0])
    {
        copy_text(info.session_id, sizeof info.session_id, app.session_id);
        copy_text(info.block_id, sizeof info.block_id, app.focused);
    }
    else
    {
        return 0;
    }
    Json *reply = pane_block_method_sync(info.session_id, info.block_id, method, "{}", 3000);
    if (!reply)
    {
        prefix_error("%s: ", command);
        return -1;
    }
    json_free(reply);
    return 0;
}

static s32 command_paneclear(Args *a)
{
    return pane_terminal_call(a, "paneclear", "clear");
}

static s32 command_panereset(Args *a)
{
    return pane_terminal_call(a, "panereset", "reset");
}

// ---------------------------------------------------------------------------
// balance: every split of the layout shares its space evenly

static s32 pane_leaves(const Json *node, const char *dir)
{ // panes along one direction
    const Json *sp = json_get(node, "split");
    if (!sp || strcmp(json_get_str(sp, "direction", ""), dir) != 0)
    {
        return 1;
    }
    return pane_leaves(json_get(sp, "before"), dir) + pane_leaves(json_get(sp, "after"), dir);
}

static const char *pane_edge(const Json *node, bool take_after)
{
    for (s32 depth = 0; node && depth < 64; depth++)
    {
        const char *id = json_get_str(node, "block_id", NULL);
        if (id)
        {
            return id;
        }
        node = json_get(json_get(node, "split"), take_after ? "after" : "before");
    }
    return "";
}

static void pane_balance_node(const Json *node, s32 depth)
{
    const Json *sp = json_get(node, "split");
    if (!sp || depth > 64)
    {
        return;
    }
    const char *dir = json_get_str(sp, "direction", "horizontal");
    const Json *before = json_get(sp, "before"), *after = json_get(sp, "after");
    s32 nb = pane_leaves(before, dir), na = pane_leaves(after, dir);
    Buffer b = {0};
    buffer_printf(&b, "\"direction\":\"%s\",\"ratio\":%.4f", dir, (f64)nb / (nb + na));
    json_kv(&b, "before_block_id", pane_edge(before, true));
    json_kv(&b, "after_block_id", pane_edge(after, false));
    session_call("session.resize_pane", (char *)b.p);
    buffer_free(&b);
    pane_balance_node(before, depth + 1);
    pane_balance_node(after, depth + 1);
}

static s32 command_panebalance(Args *a)
{
    const Json *t = view_tiled_layer();
    if (t)
    {
        pane_balance_node(json_get(t, "layout"), 0);
    }
    return 0;
}

// ---------------------------------------------------------------------------
// scrolling

static s32 command_panescroll(Args *a)
{
    const char *w = a->argc > 1 ? a->argv[1] : "";
    Pane *p = pane_focused();
    s32 page = p ? MAX(p->h - 1, 1) : 20;
    if (!strcmp(w, "pageup"))
    {
        pane_scroll_focused(-page);
    }
    else if (!strcmp(w, "pagedown"))
    {
        pane_scroll_focused(page);
    }
    else if (!strcmp(w, "top"))
    {
        pane_scroll_focused(-1000000000);
    }
    else if (!strcmp(w, "bottom"))
    {
        pane_scroll_focused(1000000000);
    }
    else if (!strcmp(w, "prompt"))
    { // NORMAL mode, at the shell's prompt before or after ([[ and ]])
        const char *which = a->argc > 2 ? a->argv[2] : "";
        if (strcmp(which, "next") != 0 && strcmp(which, "previous") != 0)
        {
            fail("panescroll: prompt next or prompt previous");
            return -1;
        }
        if (app.mode != MODE_NORMAL)
        {
            mode_set(MODE_NORMAL);
        }
        normal_run_named(!strcmp(which, "next") ? "next-prompt" : "previous-prompt");
    }
    else if (*w)
    {
        pane_scroll_focused(atoi(w));
    }
    else
    {
        fail("panescroll: N, pageup, pagedown, top, bottom or prompt");
        return -1;
    }
    return 0;
}
