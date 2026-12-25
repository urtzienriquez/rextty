// Commands that arrange panes and tabs: moving them, floating panes, balancing the splits, and sending keys or
// scrolling.

// how much of its edge p shares with q, q beside it that way (0: q isn't)
static s32 pane_shared_edge(const Pane *pane, const Pane *q, s32 dir)
{
    if (q == pane || q->z != 0 || q->w <= 0 || q->h <= 0) // (only the tiled layout's panes that are shown)
    {
        return 0;
    }
    bool beside;
    s32 shared;
    if (dir == 0 || dir == 3)
    {
        beside = dir == 0 ? q->x + q->w + 1 == pane->x : pane->x + pane->w + 1 == q->x;
        shared = MIN(pane->y + pane->h, q->y + q->h) - MAX(pane->y, q->y);
    }
    else
    {
        beside = dir == 2 ? q->y + q->h + 1 == pane->y : pane->y + pane->h + 1 == q->y;
        shared = MIN(pane->x + pane->w, q->x + q->w) - MAX(pane->x, q->x);
    }
    return beside ? MAX(shared, 0) : 0;
}

// the pane next to p that way (sharing the most of its edge)
static Pane *pane_neighbour(Pane *pane, s32 dir)
{
    Pane *best = NULL;
    s32 best_shared = 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        s32 shared = pane_shared_edge(pane, app.panes[i], dir);
        if (shared > best_shared)
        {
            best = app.panes[i], best_shared = shared;
        }
    }
    return best;
}

static Pane *pane_focused_before(void)
{
    Pane *before = NULL;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        bool shown =
            !pane->in_other_tab && (pane->w > 0 || (app.zoomed && !pane->z)); // (one behind a zoom has no size)
        if (shown && pane->focus_order && strcmp(pane->block_id, app.focused) != 0 &&
            (!before || pane->focus_order > before->focus_order))
        {
            before = pane;
        }
    }
    return before;
}

static Pane *pane_to_focus(Pane *pane, s32 dir)
{
    Pane *best = NULL;
    s32 count = 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *q = app.panes[i];
        if (pane_shared_edge(pane, q, dir))
        {
            count++;
            best = !best || q->focus_order > best->focus_order ? q : best;
        }
    }
    return count > 1 && !best->focus_order ? NULL : best; // (none focused since rextty attached: Rex knows)
}

// the direction of the split a window is one side of (NULL: none)
static const char *pane_split_direction(const Json *node, const char *block_id)
{
    const Json *split = json_get(node, "split");
    if (!split)
    {
        return NULL;
    }
    const Json *sides[] = {json_get(split, "before"), json_get(split, "after")};
    const char *found = NULL;
    for (s32 i = 0; i < 2 && !found; i++)
    {
        found = !strcmp(json_get_str(sides[i], "block_id", ""), block_id) ? json_get_str(split, "direction", NULL)
                                                                          : pane_split_direction(sides[i], block_id);
    }
    return found;
}

// Neovim's <C-w>x: the window and the next of its row or column (the last: the one before) change places; the focus
// stays where it is on the screen
static void pane_swap_next(void)
{
    Pane *pane = pane_focused();
    const Json *tiled = view_tiled_layer();
    const char *direction = pane && tiled ? pane_split_direction(json_get(tiled, "layout"), pane->block_id) : NULL;
    if (!direction)
    {
        return;
    }
    bool row = !strcmp(direction, "horizontal");
    Pane *q = pane_neighbour(pane, row ? 3 : 1);
    q = q ? q : pane_neighbour(pane, row ? 0 : 2);
    if (q)
    {
        view_change_begin();
        session_call_ids("session.swap_blocks", "block_id", pane->block_id, "other_block_id", q->block_id);
        session_call_ids("session.focus_block", "block_id", q->block_id, NULL, NULL);
        view_change_end();
    }
}

static s32 command_windowswap(Args *a)
{
    if (a->argc < 2)
    {
        pane_swap_next();
        return 0;
    }
    s32 d = command_direction_arg(a);
    if (d < 0)
    {
        return -1;
    }
    Pane *pane = pane_focused(), *q = pane ? pane_neighbour(pane, d) : NULL;
    if (!q)
    {
        return 0;
    }
    session_call_ids("session.swap_blocks", "block_id", pane->block_id, "other_block_id", q->block_id);
    return 0;
}

// a picker whose choices are kept until it answers (in their own arena)
static struct
{
    Arena *arena;
    char **ids;
    char **lines;
    const char *header; // PickerOptions.header
    s32 count, id_capacity, line_capacity;
    ChoiceDone done;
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

// the choice with this id goes first
static void choice_put_first(const char *id)
{
    for (s32 i = choice.count - 1; i > 0; i--)
    {
        if (!strcmp(choice.ids[i], id))
        {
            char *first_id = choice.ids[i], *line = choice.lines[i];
            memmove(choice.ids + 1, choice.ids, (u64)i * sizeof *choice.ids);
            memmove(choice.lines + 1, choice.lines, (u64)i * sizeof *choice.lines);
            choice.ids[0] = first_id, choice.lines[0] = line;
            return;
        }
    }
}

static void choice_on_pick(void *context, s32 index, const char *query, const char *key)
{
    if (index >= 0 && index < choice.count)
    {
        choice.done(index);
    }
    choice_free();
}

static s32 choice_open(PickerOptions picker_options, ChoiceDone done, const char *empty)
{
    if (!choice.count && !choice.header)
    {
        choice_free();
        if (empty)
        {
            notify(false, "%s", empty);
            return 0;
        }
        fail("nothing to choose");
        return -1;
    }
    choice.done = done;
    picker_options.header = choice.header;
    picker_options.ids = (const char *const *)choice.ids;
    if (picker_open((const char **)choice.lines, choice.count, &picker_options, choice_on_pick, NULL, 0))
    {
        choice_free();
        return -1;
    }
    return 0;
}

// to the right of another, in its tab
static void pane_move_beside(const char *block_id, const char *anchor)
{
    hidden_move(&(HiddenMove){block_id, anchor, false, true, 0});
}

static void pane_move_to(const char *window_id)
{
    const Json *w = view_tab_json(window_id);
    const char *anchor = json_get_str(w, "focused_block_id", NULL);
    if (!anchor || !app.focused[0])
    {
        notify(true, "windowtotab: that tab has no window to go beside");
        return;
    }
    pane_move_beside(app.focused, anchor);
}

// A tab's row in a list: its number, % (shown) or # (the one before it), the name you gave it, what is in its windows,
// and its progress, muted and unread. (The bar calls a tab without a name by its focused window's: here all are named.)
#define TAB_ROW_TITLES "  #\t\tname\twindows"
static const char *tab_row(Arena *arena, s32 index)
{
    const Tab *tab = &app.tabs[index];
    Buffer row = {.arena = arena}, windows = {.arena = arena};
    char number[16], marks[64], progress[24];
    snprintf(number, sizeof number, "%3d", index + app.opt.tab_base_index);
    picker_cell(&row, number);
    picker_cell(&row, !strcmp(tab->id, app.active_tab) ? "%" : !strcmp(tab->id, app.previous_tab) ? "#" : "");
    picker_cell(&row, tab_has_name(tab->label) ? tab->label : "");
    for (const Json *l = json_first(view_tab_json(tab->id), "layers"); l; l = l->next)
    {
        for (const Json *b = json_first(l, "blocks"); b; b = b->next)
        {
            char name[160];
            buffer_append_text(&windows, windows.len ? ", " : "");
            buffer_append_text(&windows, title_of_block(json_get_str(b, "block_id", ""), name, sizeof name));
        }
    }
    buffer_append_byte(&windows, 0);
    picker_cell(&row, (char *)windows.p);
    activity_tab_progress(tab->id, progress, sizeof progress);
    snprintf(marks, sizeof marks, "%s%s%s", progress, activity_tab_is_muted(tab->id) ? " " DRAW_ICON_MUTED : "",
             activity_tab_is_unread(tab->id) ? " •" : "");
    picker_cell(&row, marks[0] == ' ' ? marks + 1 : marks);
    buffer_append_byte(&row, 0);
    return (char *)row.p;
}

static void pane_on_pick_tab(s32 index)
{
    pane_move_to(choice.ids[index]);
}

typedef struct
{
    char block_id[96];   // the pane
    char before_tab[96]; // the tab the new one goes before ("": last)
    char to_session[96]; // the session the new tab goes to ("": it stays, and has the focus)
    char from_tab[96];   // (then: the tab that stays on screen)
    PaneInNewTab then;
} PaneToNewTab;

static void tab_transfer(const char *tab_id, const char *session_id)
{
    session_call_ids("session.transfer_window", "window_id", tab_id, "to_session_id", session_id);
}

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
        app.hidden_coming = false;
        notify(true, "no new tab: %s", json_get_str(error, "message", "?"));
        return;
    }
    view_change_begin();
    pane_move_beside(move->block_id, waiting);
    session_call_ids("block.close", "block_id", waiting, NULL, NULL);
    if (move->before_tab[0])
    {
        session_call_ids("session.move_window", "window_id", tab, "before_window_id", move->before_tab);
    }
    hidden_remove(move->block_id);
    if (move->to_session[0])
    { // (the focus came along with the pane: back first, or Rex goes to the tab beside the one that leaves)
        session_call_ids("session.focus_window", "window_id", move->from_tab, NULL, NULL);
        tab_transfer(tab, move->to_session);
    }
    else
    {
        session_call_ids("session.focus_block", "block_id", move->block_id, NULL, NULL);
    }
    if (move->then)
    {
        move->then(tab, move->block_id);
    }
    view_change_end();
}

static void pane_make_tab(const PaneToNewTab *move)
{
    session_call_with("session.new_window",
                      "\"focus\":false,\"layout\":{\"block\":{\"flavor\":\"" SHELL_FLAVOR
                      "\",\"options\":{\"shell\":\"none\",\"login\":false,\"command\":[\"cat\"]}}}",
                      pane_on_new_tab, move, sizeof *move);
}

static void pane_to_new_tab(const char *block_id, const char *before_tab, PaneInNewTab then)
{
    PaneToNewTab move = {.then = then};
    copy_text(move.block_id, sizeof move.block_id, block_id);
    copy_text(move.before_tab, sizeof move.before_tab, before_tab);
    pane_make_tab(&move);
}

// a new tab for it, after this one
static void pane_to_tab_after(const char *block_id)
{
    s32 current = tab_current_index();
    pane_to_new_tab(block_id, current + 1 < app.tab_count ? app.tabs[current + 1].id : "", NULL);
}

// :windowtotab: choose a tab to move the pane to; :windowtotab new: to a new tab, after this one (Neovim's <C-w>T)
static s32 command_windowtotab(Args *a)
{
    if (command_arg(a, 1) && !strcmp(command_arg(a, 1), "new"))
    {
        if (!app.focused[0] || pane_count_in_tab() < 2)
        {
            fail("windowtotab: the window is alone in its tab");
            return -1;
        }
        pane_to_tab_after(app.focused);
        return 0;
    }
    choice_begin();
    for (s32 i = 0; i < app.tab_count; i++)
    {
        if (!strcmp(app.tabs[i].id, app.active_tab))
        {
            continue;
        }
        choice_add(app.tabs[i].id, tab_row(choice.arena, i));
    }
    if (!choice.count)
    {
        choice_free();
        fail("windowtotab: no other tab");
        return -1;
    }
    choice_put_first(app.previous_tab);
    return choice_open(
        (PickerOptions){.prompt = "move window to tab ", .titles = TAB_ROW_TITLES, .keys = {{"<CR>", "move it there"}}},
        pane_on_pick_tab, NULL);
}

// :tabmove N (or :Ntabmove): after tab N (one before the first: first); +N, -N: N places on or back;
// #: after the tab shown before; $ or nothing: last, as Neovim's; backward and forward: one place
static s32 command_tabmove(Args *a)
{
    s32 current = tab_current_index(), last = app.tab_count - 1, to;
    if (current < 0)
    {
        return 0;
    }
    char count[16], *end;
    const char *word = command_arg_or_count(a, 1, count, sizeof count);
    if (word && !strcmp(word, "#"))
    { // (after the tab shown before)
        s32 before = tab_index_of(app.previous_tab);
        if (before < 0)
        {
            fail("tabmove: no tab was shown before this one");
            return -1;
        }
        to = before < current ? before + 1 : before;
    }
    else if (!word || !strcmp(word, "$"))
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
            fail("tabmove: N, +N, -N, #, $, backward or forward");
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
            fail("tabmove: N, +N, -N, #, $, backward or forward");
            return -1;
        }
        after = MAX(after, -1);
        to = (s32)(after < current ? after + 1 : after); // (the tabs after it move back a place when it leaves)
    }
    if (to == current)
    {
        return 0;
    }
    const char *before = to < current ? app.tabs[to].id : to < last ? app.tabs[to + 1].id : NULL;
    session_call_ids("session.move_window", "window_id", app.active_tab, "before_window_id", before);
    return 0;
}

static void tabs_on_pick(s32 index)
{
    tab_focus_id(choice.ids[index]);
}

// (each looks its tab up again: an autocmd can have changed them)
static s32 tabs_close_one(const char *id)
{
    return tab_close(id, false);
}

static void tabs_close(void *context, const PickerRows *rows)
{
    view_change_begin();
    picker_each(rows, tabs_close_one, "closed", "tab");
    view_change_end();
}

// the session's tabs, to go to one, as Neovim's :tabs lists them; the one shown before is chosen
static s32 command_tabs(Args *a)
{
    choice_begin();
    for (s32 i = 0; i < app.tab_count; i++)
    {
        const char *row = tab_row(choice.arena, i);
        if (!strcmp(app.tabs[i].id, app.active_tab))
        {
            choice.header = row;
        }
        else
        {
            choice_add(app.tabs[i].id, row);
        }
    }
    choice_put_first(app.previous_tab);
    return choice_open((PickerOptions){.prompt = "tab ",
                                       .titles = TAB_ROW_TITLES,
                                       .keys = {{"<CR>", "go to it"}, {"<C-x>", "close it"}},
                                       .many = "<C-x>",
                                       .stays = "<C-x>",
                                       .act = tabs_close,
                                       .refresh = "tabs"},
                       tabs_on_pick, NULL);
}

// the tab, or the pane in a tab of its own, to another session; this one stays on screen
static void pane_or_tab_to_session(bool pane, const char *session_id, const char *label)
{
    view_change_begin();
    if (pane && pane_count_in_tab() > 1)
    {
        PaneToNewTab move = {0};
        copy_text(move.block_id, sizeof move.block_id, view_bring_home(app.focused));
        copy_text(move.to_session, sizeof move.to_session, session_id);
        copy_text(move.from_tab, sizeof move.from_tab, app.active_tab);
        pane_make_tab(&move);
    }
    else
    {
        views_bring_home(view_tab_json(app.active_tab));
        tab_transfer(app.active_tab, session_id);
    }
    view_change_end();
    notify(false, "moved the %s to %s", pane ? "buffer" : "tab", label);
}

static void tab_on_pick_session(s32 index)
{
    pane_or_tab_to_session(false, choice.ids[index], choice.lines[index]);
}

static void pane_on_pick_session(s32 index)
{
    pane_or_tab_to_session(true, choice.ids[index], choice.lines[index]);
}

static s32 command_to_session(Args *a, bool pane)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *sessions;
    s32 count = session_list(scratch.arena, &sessions), current = 0, to = -1;
    if (count <= 1)
    {
        scratch_end(scratch);
        fail("no other session");
        return -1;
    }
    while (current < count - 1 && strcmp(sessions[current].id, app.session_id) != 0)
    {
        current++;
    }
    const char *which = a->argc > 1 ? a->rest : NULL;
    if (!which)
    {
        choice_begin();
        for (s32 i = 0; i < count; i++)
        {
            if (i != current)
            {
                choice_add(sessions[i].id, sessions[i].label);
            }
        }
        scratch_end(scratch);
        choice_put_first(app.previous_session);
        return choice_open((PickerOptions){.prompt = pane ? "move buffer to session " : "move tab to session ",
                                           .titles = "name",
                                           .keys = {{"<CR>", "move it there"}}},
                           pane ? pane_on_pick_session : tab_on_pick_session, NULL);
    }
    if (!strcmp(which, "next") || !strcmp(which, "+"))
    {
        to = (current + 1) % count;
    }
    else if (!strcmp(which, "previous") || !strcmp(which, "-"))
    {
        to = (current + count - 1) % count;
    }
    for (s32 i = 0; i < count && to < 0; i++)
    {
        to = i != current && target_matches(which, sessions[i].id, sessions[i].label) ? i : -1;
    }
    if (to >= 0)
    {
        pane_or_tab_to_session(pane, sessions[to].id, sessions[to].label);
    }
    else
    {
        fail("no other session %s", which);
    }
    scratch_end(scratch);
    return to < 0 ? -1 : 0;
}

static s32 command_tabtosession(Args *a)
{
    return command_to_session(a, false);
}

static s32 command_buffertosession(Args *a)
{
    return app.focused[0] ? command_to_session(a, true) : 0;
}

// ---------------------------------------------------------------------------
// floating panes

static s32 command_windowfloat(Args *a)
{
    if (!app.focused[0])
    {
        return 0;
    }
    const Json *l = view_layer_of(app.focused);
    if (l && !strcmp(json_get_str(l, "kind", ""), "floating"))
    { // back into the layout
        const Json *blocks = json_get(view_tiled_layer(), "blocks");
        const char *anchor = blocks && blocks->child ? json_get_str(blocks->child, "block_id", NULL) : NULL;
        if (!anchor)
        {
            fail("the tab has no tiled window to go beside");
            return -1;
        }
        pane_move_beside(app.focused, anchor);
        return 0;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, app.focused);
    buffer_append_text(&b, ",\"bounds\":[0.1,0.1,0.8,0.8]");
    session_call("session.float_block", (char *)b.p);
    buffer_free(&b);
    return 0;
}

static s32 command_floatnew(Args *a)
{
    shell_new("session.new_layer", "\"bounds\":[0.1,0.08,0.8,0.84],\"focus\":true", a->rest, NULL, NULL);
    return 0;
}

// the floating layer of the focused pane, or NULL (and fail, naming the command)
static const Json *float_focused(const char *command)
{
    const Json *layer = app.focused[0] ? view_layer_of(app.focused) : NULL;
    if (!layer || strcmp(json_get_str(layer, "kind", ""), "floating") != 0)
    {
        fail("%s: the window isn't floating (:floats lists the floats)", command);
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
    s64 cells = command_arg(a, 2) ? strtol(command_arg(a, 2), NULL, 10) : app.opt.window_resize_step;
    cells = cells > 0 ? MIN(cells, 10000) : app.opt.window_resize_step;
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
static s32 float_visible_without(const Json *skip);
static void float_set_state(const char *layer_id, bool minimized, bool focus);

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
    const Json *layer = float_focused("floatclose");
    if (!layer)
    {
        return -1;
    }
    char layer_id[96];
    copy_text(layer_id, sizeof layer_id, json_get_str(layer, "layer_id", ""));
    if (closing_windows(&(Closing){.layer = layer}, a->bang) ||
        !(layer = float_focused("floatclose"))) // (again: the autocmds can have changed the view)
    {
        return -1;
    }
    if (strcmp(layer_id, json_get_str(layer, "layer_id", "")))
    {
        return 0; // (and the focus: this float's windows weren't asked)
    }
    if (!float_visible_without(layer))
    { // (Rex keeps a window visible in a tab: one of a minimized float comes back, or the tab closes)
        const Json *other = json_first(view_tab_json(app.active_tab), "layers");
        while (other && (other == layer || !json_len(json_get(other, "blocks"))))
        {
            other = other->next;
        }
        if (!other)
        {
            hidden_close_tab(app.active_tab, a->bang);
            return 0;
        }
        float_set_state(json_get_str(other, "layer_id", ""), false, false);
    }
    if (!app.opt.hidden && !app.second_view_count)
    {
        return float_layer_call("floatclose", "session.close_layer");
    }
    hidden_close_layer(layer);
    return 0;
}

// the panes of the active tab that stay visible without the layer skip (NULL: with every layer shown)
static s32 float_visible_without(const Json *skip)
{
    s32 count = 0;
    for (const Json *l = json_first(view_tab_json(app.active_tab), "layers"); l; l = l->next)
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
        fail("floatminimize: the tab's only visible windows");
        return -1;
    }
    float_set_state(json_get_str(layer, "layer_id", ""), true, false);
    return 0;
}

// minimize the focused float, or bring the minimized ones back; "all": minimize every float of the tab
static s32 command_floatminimize(Args *a)
{
    const char *which = command_arg(a, 1);
    const Json *layers = json_get(view_tab_json(app.active_tab), "layers");
    if (which && strcmp(which, "all") != 0)
    {
        fail("floatminimize: all, or nothing (the focused float)");
        return -1;
    }
    if (which)
    {
        s32 count = 0;
        if (!json_len(json_get(view_tiled_layer(), "blocks")))
        {
            fail("floatminimize: the tab has no tiled window to keep visible");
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
            notify(false, "no floating window to minimize");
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
        notify(false, "no floating window to minimize or bring back");
    }
    return 0;
}

// (looked up again: the view may have changed while the list was open)
static const Json *float_layer_of(const char *layer_id)
{
    for (const Json *l = json_first(view_tab_json(app.active_tab), "layers"); l; l = l->next)
    {
        if (!strcmp(json_get_str(l, "layer_id", ""), layer_id))
        {
            return l;
        }
    }
    fail("that floating window is gone");
    return NULL;
}

static s32 float_minimize_one(const char *layer_id)
{
    const Json *layer = float_layer_of(layer_id);
    return !layer ? -1 : !strcmp(json_get_str(layer, "state", "normal"), "minimized") ? 0 : float_minimize(layer);
}

static void floats_act(void *context, const PickerRows *rows)
{
    if (!strcmp(rows->key, "<C-x>"))
    {
        picker_each(rows, float_minimize_one, "minimized", "floating window");
        return;
    }
    for (s32 i = 0; i <= rows->count; i++)
    { // (the one the cursor was on last: focused, over the others)
        bool last = i == rows->count;
        if ((last || i != rows->current) && float_layer_of(rows->ids[last ? rows->current : i]))
        {
            float_set_state(rows->ids[last ? rows->current : i], false, last);
        }
    }
    if (error_message()[0])
    {
        notify_failure("floats");
    }
}

// the active tab's floating panes, front first: enter brings one back and focuses it, ctrl-x minimizes it
static s32 command_floats(Args *a)
{
    const Json *layers = json_get(view_tab_json(app.active_tab), "layers");
    Arena *arena = arena_create(4096);
    s32 first = json_len(layers), size = first;
    const char **rows = arena_push_array(arena, const char *, size);
    char **layer_ids = arena_push_array(arena, char *, size);
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    { // (back to front in the view: filled from the end, front first)
        if (!strcmp(json_get_str(l, "kind", ""), "tiled"))
        {
            continue;
        }
        const Json *blocks = json_get(l, "blocks");
        const char *block_id = blocks && blocks->child ? json_get_str(blocks->child, "block_id", "") : "";
        char name[200], title[160];
        s32 more = json_len(blocks) - 1;
        snprintf(name, sizeof name, more > 0 ? "%s +%d" : "%s", title_of_block(block_id, title, sizeof title), more);
        first--;
        layer_ids[first] = arena_copy_text(arena, json_get_str(l, "layer_id", ""));
        Buffer row = {.arena = arena};
        picker_cell(&row, name);
        picker_cell(&row, !strcmp(json_get_str(l, "state", "normal"), "minimized") ? "minimized" : "shown");
        buffer_append_byte(&row, 0);
        rows[first] = (char *)row.p;
    }
    if (first == size)
    {
        arena_release(arena);
        notify(false, "no floating windows in this tab (:floatnew opens one)");
        return 0;
    }
    PickerOptions picker_options = {.prompt = "float ",
                                    .titles = "name\tstate",
                                    .keys = {{"<CR>", "bring it back"}, {"<C-x>", "minimize it"}},
                                    .many = "<CR> <C-x>",
                                    .stays = "<C-x>",
                                    .act = floats_act,
                                    .ids = (const char *const *)layer_ids + first,
                                    .refresh = "floats",
                                    .keep_order = true,
                                    .arena = arena};
    return picker_open(rows + first, size - first, &picker_options, NULL, NULL, 0);
}

// a pane named, or given back the name Rex makes for it (an empty name)
static s32 pane_rename(const char *block_id, const char *name)
{
    if (view_label_buffer(name))
    { // (it would be taken for a second window's place, and closed)
        fail("bufferrename: a name can't start with \"rextty-view\": rextty uses it itself");
        return -1;
    }
    session_call_ids("session.set_block_label", "label", name, "block_id", block_id);
    return 0;
}

static void pane_on_rename(void *context, s32 index, const char *text, const char *key)
{
    if (text && pane_rename((const char *)context, text))
    {
        notify_failure(NULL);
    }
}

// name the focused pane: its name shows in its border, its tab's name and the lists; none asks (empty gives back
// Rex's)
static s32 command_bufferrename(Args *a)
{
    if (!app.focused[0])
    {
        fail("bufferrename: no buffer");
        return -1;
    }
    if (a->rest && *a->rest)
    {
        return pane_rename(app.focused_buffer, a->rest);
    }
    const char *label = view_block_label(app.focused_buffer);
    prompt_open("rename buffer (empty: its own name): ", label ? label : "", false, pane_on_rename, app.focused_buffer,
                strlen(app.focused_buffer) + 1);
    return 0;
}

// :panes's list: the panes, in the minibuffer's arena (released after done)
typedef struct
{
    PaneInfo *panes;
    s32 count;
    bool all; // of every session: enter goes to the buffer's window (one of another session can't be shown here)
} PaneList;

static void panes_on_pick(void *context, s32 index, const char *query, const char *key)
{
    const PaneList *list = context;
    if (index < 0 || index >= list->count)
    {
        return;
    }
    const PaneInfo *info = &list->panes[index];
    if (!key && !list->all)
    {
        view_show(info->block_id);
        return;
    }
    navigation_defer_switch(info->session_id, info->block_id);
}

// a row's id is "SESSION BUFFER": the session's; block_id: the buffer's
static const char *panes_row_ids(Arena *arena, const char *id, const char **block_id)
{
    char *session_id = arena_copy_text(arena, id), *space = strchr(session_id, ' ');
    *space = 0;
    *block_id = space + 1;
    return session_id;
}

static s32 panes_end(const char *id)
{
    ArenaTemp scratch = scratch_begin(NULL);
    const char *block_id, *session_id = panes_row_ids(scratch.arena, id, &block_id);
    s32 result = hidden_end(session_id, block_id, false);
    scratch_end(scratch);
    return result;
}

static void panes_act(void *context, const PickerRows *rows)
{
    if (!strcmp(rows->key, "<C-x>"))
    {
        view_change_begin();
        picker_each(rows, panes_end, "ended", "buffer");
        view_change_end();
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    view_change_begin();
    for (s32 i = rows->count - 1; i >= 0; i--)
    { // (each goes right after the focused window or tab: the last first, so that they end in the list's order)
        const char *block_id;
        panes_row_ids(scratch.arena, rows->ids[i], &block_id);
        if (!strcmp(rows->key, "<C-t>"))
        {
            view_show_in_tab(block_id);
        }
        else
        {
            view_show_beside(block_id, !strcmp(rows->key, "<C-s>") ? "vertical" : "horizontal", "after");
        }
    }
    view_change_end();
    scratch_end(scratch);
}

static bool panes_ask(void *context, const PickerRows *rows, char *question, u64 size)
{
    if (strcmp(rows->key, "<C-x>") != 0)
    {
        return false;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    const char **titles = arena_push_array(scratch.arena, const char *, rows->count);
    s32 asked = 0;
    for (s32 i = 0; i < rows->count; i++)
    {
        const char *block_id, *session_id = panes_row_ids(scratch.arena, rows->ids[i], &block_id);
        char title[160];
        titles[i] = arena_copy_text(scratch.arena, title_of_block(block_id, title, sizeof title));
        asked += hidden_end_asks(session_id, block_id);
    }
    char names[240];
    picker_names(names, sizeof names, titles, rows->count);
    scratch_end(scratch);
    if (rows->count == 1)
    {
        snprintf(question, size, "end %s, for good?", names);
    }
    else if (asked == rows->count)
    {
        snprintf(question, size, "end %d buffers (%s), for good?", rows->count, names);
    }
    else
    { // (:undo brings the others back)
        snprintf(question, size, "end %d buffers (%s), %d of them for good?", rows->count, names, asked);
    }
    return asked > 0;
}

// the one used last first (the focused one), then those not used since rextty attached, by number
static s32 panes_compare(const void *x, const void *y)
{
    const PaneInfo *a = x, *b = y;
    u64 a_order = target_used_order(a->block_id), b_order = target_used_order(b->block_id);
    if (a_order != b_order || a->number != b->number)
    {
        return a_order != b_order ? (a_order > b_order ? -1 : 1) : a->number - b->number;
    }
    s32 by_session = strcmp(a->session_name, b->session_name); // (other sessions': no numbers)
    return by_session ? by_session : a->tab_index - b->tab_index;
}

// The session's buffers (all: every session's), to go to one, the one used last chosen (the focused one is above): type
// its number, program, name, tab, session or state ("blocked"). The marks are Neovim's :ls's: % the focused one, # the
// one focused before it, a in a window, h hidden.
static s32 buffers_open(bool all)
{
    picker_close(); // (one open: its callback lets go of what it has)
    Arena *arena = arena_create(16 * 1024);
    PaneInfo *items;
    s32 count = target_pane_list(arena, all ? NULL : app.session_id, &items);
    if (count <= 0)
    {
        arena_release(arena);
        fail("no buffers");
        return -1;
    }
    qsort(items, (u64)count, sizeof *items, panes_compare);
    const char **lines = arena_push_array(arena, const char *, count);
    const char **ids = arena_push_array(arena, const char *, count), *previous = target_previous_buffer();
    for (s32 i = 0; i < count; i++)
    {
        const PaneInfo *info = &items[i];
        Buffer id = {.arena = arena};
        buffer_printf(&id, "%s %s", info->session_id, info->block_id);
        ids[i] = (char *)id.p;
        const Pane *pane = pane_by_id(info->block_id);
        const Activity *activity = activity_get(info->block_id);
        const char *known = title_get(info->block_id), *title = title_own(info->block_id);
        const char *program = activity && activity->program[0] ? activity->program : known ? known : "";
        if (!*program && !*info->name && !*title)
        { // (a buffer of another session that nothing is known of yet)
            program = info->label;
        }
        Buffer row = {.arena = arena};
        if (all)
        {
            picker_cell(&row, info->session_name);
        }
        else
        {
            char number[16], marks[3] = {' ', info->hidden ? 'h' : 'a', 0};
            snprintf(number, sizeof number, "%3d", info->number);
            marks[0] = !strcmp(info->block_id, app.focused_buffer) ? '%'
                       : !strcmp(info->block_id, previous)         ? '#'
                                                                   : ' ';
            picker_cell(&row, number);
            picker_cell(&row, marks);
        }
        char place[200];
        target_place(info, place, sizeof place);
        bool ended = (pane && pane->exited) || (activity && activity->exited);
        picker_cell(&row, program);
        picker_cell(&row, info->name);
        picker_cell(&row, place);
        picker_cell(&row, ended ? "ended" : activity_state_word(info->block_id));
        // (what its program calls itself: Claude Code's task, a shell's directory)
        picker_cell(&row, strcmp(title, program) && strcmp(title, info->name) ? title : "");
        buffer_append_byte(&row, 0);
        lines[i] = (char *)row.p;
    }
    const char *titles =
        all ? "session\tprogram\tname\twhere\tstate\ttitle" : "  #\t\tprogram\tname\twhere\tstate\ttitle";
    PickerOptions picker_options = {.prompt = "buffer ",
                                    .keys = {{"<CR>", all ? "go to it" : "show it here"},
                                             {"<C-x>", "end it and its program"},
                                             {all ? NULL : "<C-v>", "split right"},
                                             {all ? NULL : "<C-s>", "split down"},
                                             {all ? NULL : "<C-t>", "in a new tab"},
                                             {all ? NULL : "<C-g>", "go to its window"}},
                                    .many = all ? "<C-x>" : "<C-x> <C-v> <C-s> <C-t>",
                                    .stays = "<C-x>",
                                    .act = panes_act,
                                    .asks = panes_ask,
                                    .refresh = all ? "allbuffers" : "buffers",
                                    .titles = titles,
                                    .arena = arena};
    s32 first = !strcmp(items[0].block_id, app.focused_buffer) ? 1 : 0;
    picker_options.header = first ? lines[0] : NULL;
    picker_options.ids = ids + first;
    PaneList list = {items + first, count - first, all};
    return picker_open(lines + first, count - first, &picker_options, panes_on_pick, &list, sizeof list);
}

// :buffers, Neovim's :ls
static s32 command_buffers(Args *a)
{
    return buffers_open(false);
}

static s32 command_allbuffers(Args *a)
{
    return buffers_open(true);
}

// :pane TARGET, Neovim's :buffer: go to the pane; a hidden one comes in this one's place
static s32 command_buffer(Args *a)
{
    char number[16];
    const char *target = a->rest;
    if (a->has_count)
    { // (:3b, and 3<C-^>, whose command names the one before)
        snprintf(number, sizeof number, "%d", a->count);
        target = number;
    }
    if (!target || !*target)
    {
        fail("buffer: a buffer's number or name (:ls lists them)");
        return -1;
    }
    PaneInfo info;
    if (target_pane(target, &info))
    {
        return -1;
    }
    if (strcmp(info.session_id, app.session_id) != 0)
    { // (a whole id: another session's)
        navigation_defer_switch(info.session_id, info.block_id);
        return 0;
    }
    view_show(info.block_id);
    return 0;
}

static void ports_on_pick(s32 index)
{
    clear_error();
    if (link_open(choice.ids[index]))
    {
        notify_failure(NULL);
    }
}

// the program a process of a ports reply is (by its pid): its script, argv0, or name, the first there
static const char *ports_program(const Json *reply, f64 pid)
{
    for (const Json *process = json_first(reply, "processes"); process; process = process->next)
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
    const Json *layers = json_get(view_tab_json(app.active_tab), "layers");
    ArenaTemp scratch = scratch_begin(NULL);
    const char *block_ids[128], *requests[128];
    Json *replies[128];
    s32 pane_count = 0, unsupported = 0;
    for (s32 pass = 0; pass < 2; pass++)
    { // (the focused pane's first)
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            for (const Json *b = json_first(l, "blocks"); b && pane_count < (s32)array_count(requests); b = b->next)
            {
                const char *block_id = view_buffer_of(json_get_str(b, "block_id", ""));
                bool twice = false; // (two windows of the tab show it)
                for (s32 i = 0; i < pane_count && !twice; i++)
                {
                    twice = !strcmp(block_ids[i], block_id);
                }
                if (twice || (strcmp(block_id, app.focused_buffer) == 0) != (pass == 0))
                {
                    continue;
                }
                Buffer request = {.arena = scratch.arena};
                pane_block_method_payload(&request, app.session_id, block_id, "ports", "{}");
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
        for (const Json *port = json_first(reply, "ports"); port; port = port->next)
        {
            s32 number = (s32)json_get_int(port, "port", 0, 0, 65535);
            if (strcmp(json_get_str(port, "protocol", "tcp"), "tcp") != 0 || number == last_port)
            {
                continue; // (sorted by port: 127.0.0.1 and ::1 of one port are one row)
            }
            last_port = number;
            char url[64], number_text[16];
            snprintf(url, sizeof url, "http://localhost:%d", number);
            snprintf(number_text, sizeof number_text, "%d", number);
            Buffer row = {.arena = choice.arena};
            picker_cell(&row, number_text);
            picker_cell(&row, json_get_str(port, "address", ""));
            picker_cell(&row, ports_program(reply, json_get_num(port, "pid", -1)));
            picker_cell(&row, name);
            buffer_append_byte(&row, 0);
            choice_add(url, (char *)row.p);
        }
        json_free(replies[i]);
    }
    scratch_end(scratch);
    return choice_open((PickerOptions){.prompt = "port ",
                                       .titles = "port\taddress\tprogram\tbuffer",
                                       .keys = {{"<CR>", "open it in the browser"}},
                                       .refresh = "ports"},
                       ports_on_pick,
                       pane_count && unsupported == pane_count ? "this Rex server can't list ports"
                                                               : "nothing listens on a port in this tab's windows");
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
        copy_text(info.block_id, sizeof info.block_id, app.focused_buffer);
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

static s32 command_bufferclear(Args *a)
{
    return pane_terminal_call(a, "bufferclear", "clear");
}

static s32 command_bufferreset(Args *a)
{
    return pane_terminal_call(a, "bufferreset", "reset");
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

// how many windows a layout has side by side (or one above the other: the most in any row or column), but this one
static s32 pane_count_along(const Json *node, const char *block_id, const char *direction)
{
    const Json *split = json_get(node, "split");
    if (!split)
    {
        return strcmp(json_get_str(node, "block_id", ""), block_id) != 0;
    }
    s32 before = pane_count_along(json_get(split, "before"), block_id, direction);
    s32 after = pane_count_along(json_get(split, "after"), block_id, direction);
    return !strcmp(json_get_str(split, "direction", ""), direction) ? before + after : MAX(before, after);
}

// is a window in a layout, and (at_edge) already on that side of it, at its full height or width?
static bool pane_is_in_layout(const Json *node, const char *block_id, const char *direction, bool after, bool *at_edge)
{
    const Json *split = json_get(node, "split");
    if (!split)
    {
        *at_edge = true;
        return !strcmp(json_get_str(node, "block_id", ""), block_id);
    }
    bool in_after = pane_is_in_layout(json_get(split, "after"), block_id, direction, after, at_edge);
    if (!in_after && !pane_is_in_layout(json_get(split, "before"), block_id, direction, after, at_edge))
    {
        return false;
    }
    *at_edge = *at_edge && in_after == after && !strcmp(json_get_str(split, "direction", ""), direction);
    return true;
}

typedef struct
{
    char block_id[96];
    u32 run; // app.view_run
} PaneToEdge;

static void pane_on_edge_split(void *context, const Json *payload, const Json *error)
{
    PaneToEdge *move = context;
    if (move->run != app.view_run)
    {
        return; // (another session is shown: a second window on the buffer stays there)
    }
    const Json *blocks = error ? NULL : json_get(payload, "block_ids");
    const char *waiting = blocks && blocks->child && blocks->child->type == J_STR ? blocks->child->s : NULL;
    view_change_begin();
    view_on_changed(&move->run, payload, error);
    if (waiting)
    {
        session_call_ids("session.swap_blocks", "block_id", move->block_id, "other_block_id", waiting);
        session_call_ids("session.focus_block", "block_id", move->block_id, NULL, NULL);
        session_call_ids("block.close", "block_id", waiting, NULL, NULL);
    }
    view_change_end();
}

// Neovim's <C-w>H: the window to an edge of the tab, at its full height or width. Rex moves a window only beside
// another one, but splits the whole layout for a new one: a second window on the buffer is made there, they change
// places, and that one closes. No view is asked for until all of it is done.
static s32 command_windowmove(Args *a)
{
    s32 d = command_direction_arg(a);
    if (d < 0)
    {
        return -1;
    }
    const char *direction = d == 0 || d == 3 ? "horizontal" : "vertical";
    bool after = d == 1 || d == 3;
    const Pane *pane = pane_focused();
    const Json *layout = json_get(view_tiled_layer(), "layout"), *split = json_get(layout, "split");
    bool at_edge;
    if (!pane || !split || !pane_is_in_layout(layout, pane->block_id, direction, after, &at_edge) || at_edge)
    {
        return 0; // (alone, a float, or there already)
    }
    f64 share =
        1.0 / (pane_count_along(layout, pane->block_id, direction) + 1); // (as wide as the others, were they equal)
    Buffer b = {0};
    buffer_printf(&b, "\"direction\":\"%s\",\"side\":\"%s\",\"focus\":false,\"ratio\":%.4f", direction,
                  after ? "after" : "before", after ? 1 - share : share);
    json_kv(&b, "anchor_id", json_get_str(split, "split_id", ""));
    buffer_append_text(&b, ",\"layout\":{\"block\":");
    view_block(&b, pane->buffer_id);
    buffer_append_byte(&b, '}');
    view_change_begin();
    PaneToEdge move = {.run = app.view_run};
    copy_text(move.block_id, sizeof move.block_id, pane->block_id);
    if (!session_call_with("session.new_split", (char *)b.p, pane_on_edge_split, &move, sizeof move))
    {
        app.view_change_count++;
    }
    view_change_end();
    buffer_free(&b);
    return 0;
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
    json_kv(&b, "before_block_id", view_edge_block(before, true));
    json_kv(&b, "after_block_id", view_edge_block(after, false));
    session_call("session.resize_pane", (char *)b.p);
    buffer_free(&b);
    pane_balance_node(before, depth + 1);
    pane_balance_node(after, depth + 1);
}

static s32 command_windowbalance(Args *a)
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

static s32 command_windowscroll(Args *a)
{
    const char *w = a->argc > 1 ? a->argv[1] : "";
    Pane *pane = pane_focused();
    s32 page = pane ? MAX(pane->h - 1, 1) : 20;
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
            fail("windowscroll: prompt next or prompt previous");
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
        fail("windowscroll: N, pageup, pagedown, top, bottom or prompt");
        return -1;
    }
    return 0;
}
