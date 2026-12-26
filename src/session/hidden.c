// Hidden panes, Neovim's hidden buffers: closing a pane takes it out of its tab and leaves its program running (Rex
// calls the block detached), until :bdelete or its own end. Rex's view doesn't have them: session.list_blocks does.
// Their terminals stay up to date as another tab's do (view_relayout), so that showing one is as quick as a tab.
//
// A hidden pane goes in another's place in three steps (there is no swap with one in no tab): moved beside it, the
// focus, and the other out. The split made for it goes again with the other, so it has exactly the other's place.

static HiddenPane *hidden_find(const char *block_id)
{
    for (s32 i = 0; i < app.hidden_count; i++)
    {
        if (!strcmp(app.hidden[i].block_id, block_id))
        {
            return &app.hidden[i];
        }
    }
    return NULL;
}

static bool hidden_has(const char *block_id)
{
    return hidden_find(block_id) != NULL;
}

static const char *hidden_name(const char *block_id)
{
    const HiddenPane *hidden = hidden_find(block_id);
    return hidden && *hidden->name ? hidden->name : NULL;
}

static bool hidden_from_block(const Json *block, HiddenPane *out)
{
    const char *block_id = json_get_str(block, "block_id", "");
    if (!strcmp(json_get_str(block, "placement", "placed"), "placed") || !*block_id ||
        strcmp(json_get_str(block, "creator_name", TERMINAL_CREATOR), TERMINAL_CREATOR) != 0 ||
        !strcmp(block_id, app.own_block_id) || view_label_buffer(json_get_str(block, "label", "")))
    { // (rex cp has blocks in no tab too, which are no terminals; and one that held a window's place is no buffer)
        return false;
    }
    *out = (HiddenPane){0};
    copy_text(out->block_id, sizeof out->block_id, block_id);
    copy_text(out->label, sizeof out->label, json_get_str(block, "label", ""));
    const char *name = view_label_of(block);
    copy_text(out->name, sizeof out->name, name ? name : "");
    return true;
}

static void hidden_set(const Json *reply)
{
    app.hidden_count = 0;
    for (const Json *block = json_first(reply, "blocks"); block; block = block->next)
    {
        HiddenPane hidden;
        if (hidden_from_block(block, &hidden))
        {
            *arena_array_push(app_arena(), app.hidden, app.hidden_count, app.hidden_capacity) = hidden;
        }
    }
    app.bar_dirty = true;
}

// known here at once; Rex's list says the same once it has done it
static void hidden_add(const char *block_id)
{
    if (hidden_has(block_id))
    {
        return;
    }
    HiddenPane hidden = {0};
    const char *name = view_block_label(block_id);
    copy_text(hidden.block_id, sizeof hidden.block_id, block_id);
    copy_text(hidden.name, sizeof hidden.name, name ? name : "");
    copy_text(hidden.label, sizeof hidden.label, name ? name : "shell");
    *arena_array_push(app_arena(), app.hidden, app.hidden_count, app.hidden_capacity) = hidden;
    app.bar_dirty = true;
}

static void hidden_remove(const char *block_id)
{
    HiddenPane *hidden = hidden_find(block_id);
    if (hidden)
    {
        s32 i = (s32)(hidden - app.hidden);
        memmove(hidden, hidden + 1, sizeof *hidden * (u64)(app.hidden_count - i - 1));
        app.hidden_count--;
        app.bar_dirty = true;
    }
}

static const char *hidden_recent(void)
{
    const char *recent = NULL;
    u64 order = 0;
    for (s32 i = 0; i < app.hidden_count; i++)
    {
        const Pane *pane = pane_by_id(app.hidden[i].block_id);
        if (!recent || (pane && pane->focus_order >= order))
        {
            recent = app.hidden[i].block_id, order = pane ? pane->focus_order : 0;
        }
    }
    return recent;
}

static s64 hidden_ask(const char *session_id)
{
    Buffer b = {0};
    session_payload(&b, session_id);
    s64 request_id = rex_send_request(&app.rex, "session.list_blocks", (char *)b.p);
    buffer_free(&b);
    return request_id;
}

static void hidden_take(s64 request_id)
{
    Json *reply =
        request_id < 0 ? NULL : rex_wait_reply(&app.rex, request_id, "session.list_blocks", time_now_ms() + 5000);
    if (!reply)
    {
        LOG("hidden panes: %s", error_message());
        clear_error(); // (none known: the next view asks again)
    }
    else
    {
        mark_session_blocks(app.session_id, json_first(reply, "blocks"));
    }
    hidden_set(reply);
    json_free(reply);
}

static void hidden_on_list(void *context, const Json *payload, const Json *error)
{
    if (*(u32 *)context == app.view_run && !error)
    {
        hidden_set(payload);
    }
}

static void hidden_request(void)
{
    Buffer b = {0};
    session_payload(&b, app.session_id);
    rex_call_with(&app.rex, "session.list_blocks", (char *)b.p, hidden_on_list, NULL, &app.view_run,
                  sizeof app.view_run);
    buffer_free(&b);
}

static bool hidden_on_closed(const char *block_id)
{
    if (!hidden_has(block_id))
    {
        return false;
    }
    hidden_remove(block_id);
    AutocmdArgs args = {0};
    copy_text(args.pane, sizeof args.pane, block_id);
    autocmd_emit_later("buffer_closed", &args);
    view_relayout(); // (its terminal goes)
    return true;
}

static s32 hidden_state(const char **block_id)
{
    s32 state = ACT_IDLE;
    for (s32 i = 0; i < app.hidden_count; i++)
    {
        const Activity *a = activity_get(app.hidden[i].block_id);
        s32 shown = a ? activity_shown_state(a) : ACT_IDLE;
        if (activity_urgency(shown) > activity_urgency(state))
        {
            state = shown, *block_id = app.hidden[i].block_id;
        }
    }
    return state;
}

// ---------------------------------------------------------------------------
// what :undo puts back

typedef struct
{
    Json *tab;           // the tab as it was before its panes were hidden; NULL: a close that Rex can undo
    char session_id[96]; // the tab's; of a close: the session that was closed ("": a window, tab or buffer)
    char label[160];     // (that session's)
    char next_tab[96];   // the tab after it ("": it was the last)
    f64 closed_at;       // (Rex's: it holds it for undo_seconds)
} HiddenUndo;

static HiddenUndo hidden_undos[32]; // the oldest first
static s32 hidden_undo_count;

static void hidden_undo_drop(s32 i)
{
    json_free(hidden_undos[i].tab);
    hidden_undo_count--;
    memmove(&hidden_undos[i], &hidden_undos[i + 1], sizeof hidden_undos[0] * (u64)(hidden_undo_count - i));
}

static HiddenUndo *hidden_undo_push(void)
{
    if (hidden_undo_count == (s32)array_count(hidden_undos))
    {
        hidden_undo_drop(0);
    }
    HiddenUndo *undo = &hidden_undos[hidden_undo_count++];
    *undo = (HiddenUndo){.closed_at = time_now_ms()};
    return undo;
}

static void hidden_note_close(const char *session_id, const char *label)
{
    if (app.opt.undo_seconds > 0)
    {
        HiddenUndo *undo = hidden_undo_push();
        copy_text(undo->session_id, sizeof undo->session_id, session_id);
        copy_text(undo->label, sizeof undo->label, label);
    }
}

static f64 hidden_held_ms(const HiddenUndo *undo)
{
    return undo->closed_at + app.opt.undo_seconds * 1000.0 - time_now_ms();
}

static bool hidden_held_session(const char *label, HeldSession *out)
{
    bool is_newest = true;
    for (s32 i = hidden_undo_count - 1; i >= 0; i--)
    {
        const HiddenUndo *undo = &hidden_undos[i];
        if (undo->tab)
        {
            continue; // (hidden: Rex knows of no close)
        }
        if (undo->session_id[0] && !strcmp(undo->label, label) && hidden_held_ms(undo) > 0)
        {
            *out = (HeldSession){.is_newest = is_newest, .left_ms = hidden_held_ms(undo)};
            copy_text(out->session_id, sizeof out->session_id, undo->session_id);
            return true;
        }
        is_newest = false;
    }
    return false;
}

static void hidden_forget_close(const char *session_id)
{
    for (s32 i = hidden_undo_count - 1; i >= 0; i--)
    {
        if (!hidden_undos[i].tab && !strcmp(hidden_undos[i].session_id, session_id))
        {
            hidden_undo_drop(i);
        }
    }
}

static void hidden_note_tab(const Json *tab)
{
    if (!tab)
    {
        return;
    }
    HiddenUndo *undo = hidden_undo_push();
    undo->tab = json_clone(tab);
    copy_text(undo->session_id, sizeof undo->session_id, app.session_id);
    copy_text(undo->next_tab, sizeof undo->next_tab, tab->next ? json_get_str(tab->next, "window_id", "") : "");
}

typedef struct
{
    Arena *arena;
    const char **placed; // the panes in the tab, as far as the moves have come
    s32 placed_count, placed_capacity;
    HiddenMove *moves;
    s32 move_count, move_capacity;
} HiddenPlan;

static bool hidden_plan_has(const HiddenPlan *plan, const char *block_id)
{
    for (s32 i = 0; i < plan->placed_count; i++)
    {
        if (!strcmp(plan->placed[i], block_id))
        {
            return true;
        }
    }
    return false;
}

static void hidden_plan_place(HiddenPlan *plan, const char *block_id)
{
    *arena_array_push(plan->arena, plan->placed, plan->placed_count, plan->placed_capacity) = block_id;
}

// a pane of a part of the layout: one in the tab, or (hidden) one still to come; NULL if it has none
static const char *hidden_pane_in(const HiddenPlan *plan, const Json *node, bool hidden, bool last_first, s32 depth)
{
    if (!node || depth > 64)
    {
        return NULL;
    }
    const char *id = json_get_str(node, "block_id", NULL);
    if (id)
    {
        bool placed = hidden_plan_has(plan, id);
        return (hidden ? !placed && hidden_has(id) : placed) ? id : NULL;
    }
    const Json *split = json_get(node, "split");
    const char *first =
        hidden_pane_in(plan, json_get(split, last_first ? "after" : "before"), hidden, last_first, depth + 1);
    return first
               ? first
               : hidden_pane_in(plan, json_get(split, last_first ? "before" : "after"), hidden, last_first, depth + 1);
}

// The moves that make a layout again, from the outside in: while a split's other side has one pane only, that pane has
// all of the split's place, so a move beside it makes the split as it was. The panes that ended meanwhile are left out.
static void hidden_plan_layout(HiddenPlan *plan, const Json *node, s32 depth)
{
    const Json *split = json_get(node, "split");
    if (!split || depth > 64)
    {
        return;
    }
    const Json *before = json_get(split, "before"), *after = json_get(split, "after");
    const char *in_before = hidden_pane_in(plan, before, false, true, 0); // (the ones nearest the split's border)
    const char *in_after = hidden_pane_in(plan, after, false, false, 0);
    if (!in_before != !in_after)
    {
        const char *comes = hidden_pane_in(plan, in_before ? after : before, true, false, 0);
        if (comes)
        {
            *arena_array_push(plan->arena, plan->moves, plan->move_count, plan->move_capacity) = (HiddenMove){
                comes, in_before ? in_before : in_after, !strcmp(json_get_str(split, "direction", ""), "vertical"),
                in_before != NULL, json_get_num(split, "ratio", 0.5)};
            hidden_plan_place(plan, comes);
        }
    }
    hidden_plan_layout(plan, before, depth + 1);
    hidden_plan_layout(plan, after, depth + 1);
}

static void hidden_move(const HiddenMove *move)
{
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, move->block_id);
    json_kv(&b, "anchor_block_id", move->anchor);
    buffer_printf(&b, ",\"direction\":\"%s\",\"side\":\"%s\"", move->vertical ? "vertical" : "horizontal",
                  move->after ? "after" : "before");
    if (move->ratio > 0 && move->ratio < 1)
    {
        buffer_printf(&b, ",\"ratio\":%.6f", move->ratio);
    }
    session_call("session.move_block", (char *)b.p);
    buffer_free(&b);
}

static void hidden_run_moves(HiddenPlan *plan)
{
    for (s32 i = 0; i < plan->move_count; i++)
    {
        hidden_move(&plan->moves[i]);
        hidden_remove(plan->moves[i].block_id);
    }
    plan->move_count = 0;
}

// the panes that are hidden go back in the tab as it was; plan has those in it now, one at least
static void hidden_place_tab(HiddenPlan *plan, const Json *tab)
{
    const char *focused = json_get_str(tab, "focused_block_id", "");
    bool focus = hidden_has(focused);
    const char *tiled = plan->placed[0];
    for (const Json *l = json_first(tab, "layers"); l; l = l->next)
    {
        const Json *layout = json_get(l, "layout");
        bool floating = strcmp(json_get_str(l, "kind", ""), "tiled") != 0;
        if (!hidden_pane_in(plan, layout, false, false, 0))
        { // (nothing of this layer is here: its first pane beside another, then out of the layout as a float)
            const char *first = hidden_pane_in(plan, layout, true, false, 0);
            if (!first)
            {
                continue;
            }
            hidden_move(&(HiddenMove){first, tiled, false, true, 0.5});
            hidden_remove(first);
            hidden_plan_place(plan, first);
            if (floating)
            {
                Buffer b = {0};
                buffer_append_text(&b, "\"block_id\":");
                json_quote_str(&b, first);
                buffer_append_text(&b, ",\"bounds\":");
                const Json *bounds = json_get(l, "bounds");
                bounds ? json_write(&b, bounds) : buffer_append_text(&b, "[0.1,0.1,0.8,0.8]");
                session_call("session.float_block", (char *)b.p);
                buffer_free(&b);
            }
        }
        hidden_plan_layout(plan, layout, 0);
        hidden_run_moves(plan);
        if (!floating)
        {
            const char *in_layout = hidden_pane_in(plan, layout, false, false, 0);
            tiled = in_layout ? in_layout : tiled;
        }
    }
    if (focus)
    {
        pane_focus_block(focused);
    }
}

static HiddenUndo hidden_coming_back; // a tab made again, while Rex makes the tab for it

// its first pane has a tab: the others
static void hidden_on_tab_back(const char *window_id, const char *block_id)
{
    const Json *tab = hidden_coming_back.tab;
    if (!tab)
    {
        return;
    }
    if (!strcmp(hidden_coming_back.session_id, app.session_id))
    {
        view_change_begin();
        const char *label = json_get_str(tab, "label", "");
        if (*label && strncmp(label, "Window ", 7) != 0)
        {
            session_call_ids("session.set_window_label", "window_id", window_id, "label", label);
        }
        ArenaTemp scratch = scratch_begin(NULL);
        HiddenPlan plan = {.arena = scratch.arena};
        hidden_plan_place(&plan, block_id);
        hidden_place_tab(&plan, tab);
        scratch_end(scratch);
        view_change_end();
    }
    json_free(hidden_coming_back.tab);
    hidden_coming_back.tab = NULL;
}

// false: nothing of it is hidden any more
static bool hidden_undo_tab(HiddenUndo *undo)
{
    const Json *layers = json_get(undo->tab, "layers");
    const Json *now = view_tab_json(json_get_str(undo->tab, "window_id", ""));
    ArenaTemp scratch = scratch_begin(NULL);
    HiddenPlan plan = {.arena = scratch.arena};
    const char *first = NULL; // (of the layout, if it has one: the tiled layer comes first)
    for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
    {
        const char *in_layer = hidden_pane_in(&plan, json_get(l, "layout"), true, false, 0);
        first = first ? first : in_layer;
        const Json *blocks = json_get(l, "blocks");
        for (const Json *b = now && blocks ? blocks->child : NULL; b; b = b->next)
        {
            const char *block_id = json_get_str(b, "block_id", "");
            if (view_tab_has_block(now, block_id))
            {
                hidden_plan_place(&plan, block_id);
            }
        }
    }
    if (first && plan.placed_count)
    {
        view_change_begin();
        hidden_place_tab(&plan, undo->tab);
        view_change_end();
    }
    else if (first)
    { // (the tab went with its last pane, or holds none of its panes)
        json_free(hidden_coming_back.tab);
        hidden_coming_back = *undo;
        undo->tab = NULL;
        bool next_is_here = view_tab_json(hidden_coming_back.next_tab) != NULL;
        pane_to_new_tab(first, next_is_here ? hidden_coming_back.next_tab : "", hidden_on_tab_back);
    }
    scratch_end(scratch);
    return first != NULL;
}

static bool hidden_undo(void)
{
    for (s32 i = hidden_undo_count - 1; i >= 0; i--)
    {
        HiddenUndo *undo = &hidden_undos[i];
        if (!undo->tab)
        {
            bool held = hidden_held_ms(undo) > 0;
            hidden_undo_drop(i);
            if (held)
            {
                return false;
            }
        }
        else if (!strcmp(undo->session_id, app.session_id))
        {
            bool back = hidden_undo_tab(undo);
            hidden_undo_drop(i);
            if (back)
            {
                return true;
            }
        }
    }
    return false;
}

static void hidden_free(void)
{
    while (hidden_undo_count)
    {
        hidden_undo_drop(0);
    }
    json_free(hidden_coming_back.tab);
    hidden_coming_back.tab = NULL;
}

// ---------------------------------------------------------------------------
// hiding and showing

// the panes in every tab of the session
static s32 hidden_count_visible(void)
{
    s32 count = 0;
    for (const Json *w = json_first(app.view, "windows"); w; w = w->next)
    {
        for (const Json *l = json_first(w, "layers"); l; l = l->next)
        {
            count += json_len(json_get(l, "blocks"));
        }
    }
    return count;
}

// A window closes. Its buffer stays in the others that show it, else it is hidden; the help's and the tutor's end (they
// are opened again as easily, and would fill the lists)
static void hidden_take_out(const char *block_id)
{
    if (view_leave(block_id))
    {
        return;
    }
    const char *name = view_block_label(block_id);
    if (!app.opt.hidden || (name && help_block_is_unsaved(name)))
    {
        command_close_block(block_id);
        return;
    }
    hidden_add(block_id);
    session_call_ids("session.detach_block", "block_id", block_id, NULL, NULL);
}

// Every window of these layers but one (NULL: none stays): the second views first, so that a buffer whose other
// windows all close here isn't put in one of them.
static void hidden_take_out_layers(const Json *first, const Json *end, const char *stays)
{
    for (s32 pass = 0; pass < 2; pass++)
    {
        for (const Json *l = first; l && l != end; l = l->next)
        {
            for (const Json *b = json_first(l, "blocks"); b; b = b->next)
            {
                const char *block_id = json_get_str(b, "block_id", "");
                if (view_is_second(block_id) == (pass == 0) && (!stays || strcmp(block_id, stays) != 0))
                {
                    hidden_take_out(block_id);
                }
            }
        }
    }
}

// a hidden pane in the place of one in a tab, which is hidden, or ends
static void hidden_show_at(const char *hidden_id, const char *at_id, bool end)
{
    char block_id[96], place[96]; // (copies: the ids may be in the lists that change here)
    copy_text(block_id, sizeof block_id, hidden_id);
    copy_text(place, sizeof place, at_id);
    bool zoomed = !strcmp(place, app.focused) && app.zoomed;
    view_change_begin();
    hidden_move(&(HiddenMove){block_id, place, false, true, 0.5});
    hidden_remove(block_id);
    end ? command_close_block(place) : hidden_take_out(place);
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, block_id);
    session_call("session.focus_block", (char *)b.p);
    if (zoomed)
    { // (a zoom belongs to its pane in Rex: the place stays zoomed)
        buffer_append_text(&b, ",\"zoom\":true");
        session_call("session.zoom_block", (char *)b.p);
    }
    buffer_free(&b);
    view_change_end();
}

static void hidden_show(const char *block_id)
{
    if (app.focused[0])
    {
        hidden_show_at(block_id, app.focused, false);
    }
    else
    {
        pane_to_new_tab(block_id, "", NULL);
    }
}

static void hidden_show_beside(const char *hidden_id, const char *direction, const char *side)
{
    if (!app.focused[0])
    {
        hidden_show(hidden_id);
        return;
    }
    char block_id[96];
    copy_text(block_id, sizeof block_id, hidden_id);
    view_change_begin();
    hidden_move(&(HiddenMove){block_id, app.focused, !strcmp(direction, "vertical"), !strcmp(side, "after"), 0.5});
    hidden_remove(block_id);
    session_call_ids("session.focus_block", "block_id", block_id, NULL, NULL);
    view_change_end();
}

// every window of the session shows this buffer
static bool hidden_is_only_visible(const char *buffer_id)
{
    for (const Json *w = json_first(app.view, "windows"); w; w = w->next)
    {
        for (const Json *l = json_first(w, "layers"); l; l = l->next)
        {
            for (const Json *b = json_first(l, "blocks"); b; b = b->next)
            {
                if (strcmp(view_buffer_of(json_get_str(b, "block_id", "")), buffer_id) != 0)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// The pane really ends; the session's last visible one leaves its place to a hidden one. With none, the session ends
// with it: closed as a whole, as rextty goes to another then, and Rex keeps for :undo what a client closed in a session
// only while it is there.
static void hidden_end_visible(const char *block_id, bool force)
{
    const char *recent = hidden_recent();
    if (recent && hidden_count_visible() == 1)
    {
        hidden_show_at(recent, block_id, true);
    }
    else if (!recent && hidden_is_only_visible(view_buffer_of(block_id)))
    {
        session_close_now(app.session_id, force);
    }
    else
    {
        command_close_block(block_id);
    }
}

static void hidden_close_pane(const char *block_id, bool force)
{
    view_change_begin();
    bool stays = view_leave(block_id);
    view_change_end();
    if (stays)
    {
        return;
    }
    if (!app.opt.hidden || hidden_count_visible() < 2)
    {
        hidden_end_visible(block_id, force);
        return;
    }
    view_change_begin();
    hidden_note_tab(view_tab_of(app.view, block_id));
    hidden_take_out(block_id);
    view_change_end();
}

static void hidden_close_others(void)
{
    if (app.opt.hidden && pane_count_in_tab() > 1)
    {
        hidden_note_tab(view_tab_of(app.view, app.focused));
    }
    const Json *layers = json_get(view_tab_json(app.active_tab), "layers");
    view_change_begin();
    hidden_take_out_layers(layers ? layers->child : NULL, NULL, app.focused);
    view_change_end();
}

static void hidden_close_layer(const Json *layer)
{
    const Json *blocks = json_get(layer, "blocks");
    hidden_note_tab(blocks && blocks->child ? view_tab_of(app.view, json_get_str(blocks->child, "block_id", ""))
                                            : NULL);
    view_change_begin();
    hidden_take_out_layers(layer, layer->next, NULL);
    view_change_end();
}

static char hidden_last_tab[96]; // the session's only tab, which closes once a hidden pane has another

static void hidden_take_out_tab(const Json *tab)
{
    const Json *layers = json_get(tab, "layers");
    hidden_note_tab(tab);
    view_change_begin();
    hidden_take_out_layers(layers ? layers->child : NULL, NULL, NULL);
    view_change_end();
}

static void hidden_on_last_tab(const char *window_id, const char *block_id)
{
    const Json *tab = view_tab_json(hidden_last_tab);
    if (tab && app.opt.hidden)
    {
        hidden_take_out_tab(tab);
    }
    else if (tab)
    {
        command_close_tab(hidden_last_tab);
    }
}

static void hidden_close_tab(const char *window_id, bool force)
{
    if (app.tab_count < 2 && hidden_recent())
    {
        copy_text(hidden_last_tab, sizeof hidden_last_tab, window_id);
        pane_to_new_tab(hidden_recent(), "", hidden_on_last_tab);
        return;
    }
    if (app.tab_count < 2)
    { // (the session ends with it, as with its last window)
        session_close_now(app.session_id, force);
        return;
    }
    if (!app.opt.hidden && !app.second_view_count)
    {
        command_close_tab(window_id);
        return;
    }
    hidden_take_out_tab(view_tab_json(window_id));
}

// ---------------------------------------------------------------------------
// :bdelete, :sbuffer, :bnext, :bprevious

typedef struct
{
    char session_id[96], block_id[96];
} HiddenDelete;

static s32 hidden_delete_now(const char *session_id, const char *block_id)
{
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, session_id);
    json_kv(&b, "block_id", block_id);
    buffer_append_byte(&b, '}');
    Json *reply = rex_call_sync(&app.rex, "block.close", (char *)b.p, 5000);
    buffer_free(&b);
    if (!reply)
    {
        return -1;
    }
    json_free(reply);
    return 0; // (block_closed says the rest: hidden_on_closed)
}

static void hidden_on_confirm_delete(void *context, s32 index, const char *text, const char *key)
{
    const HiddenDelete *pane = context;
    if (text && (text[0] == 'y' || text[0] == 'Y') &&
        (closing_buffer(pane->session_id, pane->block_id, false) ||
         hidden_delete_now(pane->session_id, pane->block_id)))
    {
        notify_failure("bdelete");
    }
}

// ending it can't be undone and what runs in it would be lost
static bool hidden_end_asks(const char *session_id, const char *block_id)
{
    const Pane *p = pane_by_id(block_id);
    // (at a prompt: Rex says too that the shell is in front, as any output can mark a prompt)
    return app.opt.confirm_kill && (strcmp(session_id, app.session_id) != 0 || hidden_has(block_id)) &&
           !(p && (p->exited || (p->at_prompt && normal_walk_is_shell(p))));
}

static s32 hidden_end(const char *session_id, const char *block_id, bool force)
{
    if (closing_buffer(session_id, block_id, force))
    {
        return -1;
    }
    if (!strcmp(session_id, app.session_id) && view_has_block(app.view, block_id))
    {
        hidden_end_visible(block_id, force); // (:undo brings it back; its other windows close: views_repair)
        return 0;
    }
    return hidden_delete_now(session_id, block_id);
}

static s32 hidden_delete(const char *session_id, const char *block_id, bool ask)
{
    if (!ask || !hidden_end_asks(session_id, block_id))
    {
        return hidden_end(session_id, block_id, !ask);
    }
    HiddenDelete pane = {0};
    copy_text(pane.session_id, sizeof pane.session_id, session_id);
    copy_text(pane.block_id, sizeof pane.block_id, block_id);
    char title[160], question[256];
    snprintf(question, sizeof question, "end %.150s, for good? (y/n) ", title_of_block(block_id, title, sizeof title));
    prompt_open(question, NULL, true, hidden_on_confirm_delete, &pane, sizeof pane);
    return 0;
}

// :bdelete[!] [PANE], Neovim's :bdelete
static s32 command_bdelete(Args *a)
{
    PaneInfo info;
    if (target_pane(a->rest, &info))
    {
        return -1;
    }
    return hidden_delete(info.session_id, info.block_id, !a->bang);
}

// :sbuffer [DIR] [PANE], Neovim's :sbuffer: a hidden pane in a split (no name: the one focused last)
static s32 command_sbuffer(Args *a)
{
    const char *direction, *side;
    bool has_direction = command_arg(a, 1) && !command_split_side(command_arg(a, 1), &direction, &side);
    if (!has_direction)
    {
        command_split_side("right", &direction, &side);
    }
    const char *target = has_direction ? command_text_after(a, 1) : a->rest;
    if (!target || !*target)
    {
        const char *recent = hidden_recent();
        if (!recent)
        {
            fail("no hidden buffer");
            return -1;
        }
        hidden_show_beside(recent, direction, side);
        return 0;
    }
    PaneInfo info;
    if (target_pane(target, &info))
    {
        return -1;
    }
    if (strcmp(info.session_id, app.session_id) != 0)
    {
        fail("%s is in session %s", target, info.session_name);
        return -1;
    }
    view_show_beside(info.block_id, direction, side);
    return 0;
}

// The buffer after the focused one (before it) by number, round the ends, as Neovim's :bnext; NULL: no other. The
// help's and the tutor's are left out, as Neovim leaves out its help's.
static const char *hidden_step(const char *from, s32 step)
{
    const Pane *here = pane_by_id(from), *next = NULL, *end = NULL;
    s32 number = here ? here->number : 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *pane = app.panes[i];
        const char *name = view_block_label(pane->block_id);
        if (pane == here || pane_is_second(pane) || (name && help_block_is_unsaved(name)))
        {
            continue;
        }
        if ((pane->number - number) * step > 0 && (!next || (pane->number - next->number) * step < 0))
        {
            next = pane;
        }
        if (!end || (pane->number - end->number) * step < 0)
        {
            end = pane;
        }
    }
    next = next ? next : end;
    return next ? next->block_id : NULL;
}

static s32 hidden_go(const Args *a, s32 step)
{
    s32 times = a->has_count ? MIN(MAX(a->count, 1), 1000) : 1;
    const char *next = app.focused_buffer;
    for (s32 i = 0; i < times && next; i++)
    {
        next = hidden_step(next, step);
    }
    if (!next)
    {
        notify(false, "no other buffer");
        return 0;
    }
    view_show(next);
    return 0;
}

static s32 command_bnext(Args *a)
{
    return hidden_go(a, 1);
}

static s32 command_bprevious(Args *a)
{
    return hidden_go(a, -1);
}
