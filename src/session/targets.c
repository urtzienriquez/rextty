// Naming panes, tabs and sessions as Rex's own commands do (rex focus, rex send -b): a target is 0 (the current one),
// an id or its end (rex block ls shows the last 6 characters), or a name. Here too: the list of every pane, which
// :panes, rextty.pane.list() and the targets read.

enum
{
    TARGET_SHORT_ID = 6,  // the end of an id that Rex's lists show
    TARGET_MIN_SUFFIX = 4 // a shorter end ("1", "a") would name a pane by chance
};

static const char *target_short_id(const char *block_id)
{
    u64 length = strlen(block_id);
    return length > TARGET_SHORT_ID ? block_id + length - TARGET_SHORT_ID : block_id;
}

static bool target_matches(const char *target, const char *id, const char *label)
{
    u64 length = strlen(target), id_length = strlen(id);
    if (!strcmp(target, id) || (label && *label && !strcmp(target, label)))
    {
        return true;
    }
    return length >= TARGET_MIN_SUFFIX && length < id_length && !strcmp(id + id_length - length, target);
}

static bool target_is_current(const char *target)
{
    return !target || !*target || !strcmp(target, "0");
}

// a tab's name, as tab_name() gives it for the tabs on screen: its label, else its focused pane's title
static void target_tab_name(const Json *window, char *out, u64 size)
{
    const char *label = json_get_str(window, "label", "");
    if (*label && strncmp(label, "Window ", 7) != 0)
    {
        copy_text(out, size, label);
        return;
    }
    char title[160];
    copy_text(out, size, title_of_block(json_get_str(window, "focused_block_id", ""), title, sizeof title));
}

static void target_add_view(Arena *arena, PaneInfo **items, s32 *count, s32 *capacity, const char *session_name,
                            const Json *view)
{
    const char *session_id = json_get_str(view, "session_id", "");
    const Json *tabs = json_get(view, "windows");
    s32 tab_index = app.opt.tab_base_index;
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next, tab_index++)
    {
        const Json *layers = json_get(w, "layers");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
            {
                PaneInfo *info = arena_array_push(arena, *items, *count, *capacity);
                copy_text(info->block_id, sizeof info->block_id, json_get_str(b, "block_id", ""));
                copy_text(info->session_id, sizeof info->session_id, session_id);
                copy_text(info->session_name, sizeof info->session_name, session_name);
                copy_text(info->tab_id, sizeof info->tab_id, json_get_str(w, "window_id", ""));
                target_tab_name(w, info->tab_name, sizeof info->tab_name);
                info->tab_index = tab_index;
                info->tab_active = !strcmp(info->tab_id, view == app.view ? app.active_tab
                                                                          : json_get_str(view, "active_window_id", ""));
                copy_text(info->label, sizeof info->label, json_get_str(b, "label", ""));
                const char *own = view_label_of(b);
                copy_text(info->name, sizeof info->name, own ? own : "");
                info->floating = strcmp(json_get_str(l, "kind", ""), "tiled") != 0;
            }
        }
    }
}

static s32 target_pane_list(Arena *arena, bool every_session, PaneInfo **out)
{
    PaneInfo *items = NULL;
    s32 count = 0, capacity = 0;
    target_add_view(arena, &items, &count, &capacity, app.session_label, app.view);
    if (every_session)
    {
        ArenaTemp scratch = scratch_begin(arena);
        SessionInfo *sessions;
        s32 session_count = session_list(scratch.arena, &sessions);
        if (session_count < 0)
        {
            scratch_end(scratch);
            return -1;
        }
        const char **requests = arena_push_array(scratch.arena, const char *, session_count);
        const char **labels = arena_push_array(scratch.arena, const char *, session_count);
        Json **views = arena_push_array(scratch.arena, Json *, session_count);
        s32 request_count = 0;
        for (s32 i = 0; i < session_count; i++)
        {
            if (!strcmp(sessions[i].id, app.session_id))
            {
                continue; // (the shown one: its view is here)
            }
            Buffer request = {.arena = scratch.arena};
            buffer_append_text(&request, "{\"session_id\":");
            json_quote_str(&request, sessions[i].id);
            buffer_append_byte(&request, '}');
            labels[request_count] = sessions[i].label;
            requests[request_count++] = (char *)request.p;
        }
        rex_call_sync_many(&app.rex, "session.view", requests, request_count, 2000, views);
        for (s32 i = 0; i < request_count; i++)
        {
            if (views[i]) // (a session that can't answer is left out)
            {
                target_add_view(arena, &items, &count, &capacity, labels[i], views[i]);
                json_free(views[i]);
            }
        }
        scratch_end(scratch);
    }
    *out = items;
    return count;
}

// the one pane of the list a target names: its index, -1 for none, -2 (with an error) for more than one
static s32 target_pane_in(const PaneInfo *items, s32 count, const char *target)
{
    s32 found = -1, matches = 0;
    for (s32 i = 0; i < count; i++)
    {
        if (target_matches(target, items[i].block_id, items[i].label))
        {
            found = i, matches++;
        }
    }
    if (matches > 1)
    {
        fail("%d panes are named %s: give the id (:panes shows them)", matches, target);
        return -2;
    }
    return found;
}

static s32 target_pane(const char *target, PaneInfo *out)
{
    ArenaTemp scratch = scratch_begin(NULL);
    PaneInfo *items;
    s32 count = target_pane_list(scratch.arena, false, &items), found;
    if (target_is_current(target))
    {
        found = -1;
        for (s32 i = 0; i < count && found < 0; i++)
        {
            found = !strcmp(items[i].block_id, app.focused) ? i : -1;
        }
        if (found < 0)
        {
            fail("no pane is focused");
        }
    }
    else
    { // this session's first, as Neovim's :buffer looks at its own list: a name used in another session too is still
      // this one's
        found = target_pane_in(items, count, target);
        if (found == -1)
        {
            count = target_pane_list(scratch.arena, true, &items);
            found = count < 0 ? -2 : target_pane_in(items, count, target);
        }
        if (found == -1)
        {
            fail("no pane %s (:panes lists them)", target);
        }
    }
    if (found >= 0)
    {
        *out = items[found];
    }
    scratch_end(scratch);
    return found >= 0 ? 0 : -1;
}

static s32 target_session(const char *target, char *session_id, u64 size)
{
    if (target_is_current(target))
    {
        copy_text(session_id, size, app.session_id);
        return 0;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *sessions;
    s32 count = session_list(scratch.arena, &sessions), found = -1, matches = 0;
    for (s32 i = 0; i < count; i++)
    {
        if (target_matches(target, sessions[i].id, sessions[i].label))
        {
            found = i, matches++;
        }
    }
    if (matches == 1)
    {
        copy_text(session_id, size, sessions[found].id);
    }
    else if (matches > 1)
    {
        fail("%d sessions are named %s: give the id", matches, target);
    }
    else if (count >= 0)
    {
        fail("no session %s", target);
    }
    scratch_end(scratch);
    return matches == 1 ? 0 : -1;
}
