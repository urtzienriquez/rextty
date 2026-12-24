// Naming panes, tabs and sessions as Rex's own commands do (rex focus, rex send -b): a target is 0 (the current one),
// an id or its end (rex block ls shows the last 6 characters), or a name; a pane's also its number, as Neovim's
// buffers have. A session is what an instance of Neovim is there: a pane's name and number are its session's own, and
// only its whole id names one of another session. Here too: the list of every pane, which
// :panes, rextty.buffer.list() and the targets read.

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
    if (tab_has_name(label))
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
    s32 tab_index = app.opt.tab_base_index;
    for (const Json *w = json_first(view, "windows"); w; w = w->next, tab_index++)
    {
        for (const Json *l = json_first(w, "layers"); l; l = l->next)
        {
            for (const Json *b = json_first(l, "blocks"); b; b = b->next)
            {
                if (view_label_buffer(json_get_str(b, "label", "")))
                {
                    continue; // (a second window on one that is listed)
                }
                PaneInfo *info = arena_array_push(arena, *items, *count, *capacity);
                copy_text(info->block_id, sizeof info->block_id, json_get_str(b, "block_id", ""));
                copy_text(info->session_id, sizeof info->session_id, session_id);
                copy_text(info->session_name, sizeof info->session_name, session_name);
                copy_text(info->tab_id, sizeof info->tab_id, json_get_str(w, "window_id", ""));
                target_tab_name(w, info->tab_name, sizeof info->tab_name);
                info->tab_index = tab_index;
                info->tab_named = tab_has_name(json_get_str(w, "label", ""));
                info->tab_active = !strcmp(info->tab_id, view == app.view ? app.active_tab
                                                                          : json_get_str(view, "active_window_id", ""));
                copy_text(info->label, sizeof info->label, json_get_str(b, "label", ""));
                const char *own = view_label_of(b);
                copy_text(info->name, sizeof info->name, own ? own : "");
                const Pane *pane = pane_by_id(info->block_id);
                info->number = pane ? pane->number : 0;
                info->floating = strcmp(json_get_str(l, "kind", ""), "tiled") != 0;
            }
        }
    }
}

static void target_add_hidden(Arena *arena, PaneInfo **items, s32 *count, s32 *capacity, const char *session_name,
                              const char *session_id, const HiddenPane *hidden)
{
    PaneInfo *info = arena_array_push(arena, *items, *count, *capacity);
    *info = (PaneInfo){.hidden = true};
    copy_text(info->block_id, sizeof info->block_id, hidden->block_id);
    const Pane *pane = pane_by_id(info->block_id);
    info->number = pane ? pane->number : 0;
    copy_text(info->session_id, sizeof info->session_id, session_id);
    copy_text(info->session_name, sizeof info->session_name, session_name);
    copy_text(info->label, sizeof info->label, hidden->label);
    copy_text(info->name, sizeof info->name, hidden->name);
}

static s32 target_pane_list(Arena *arena, const char *session_id, PaneInfo **out)
{
    PaneInfo *items = NULL;
    s32 count = 0, capacity = 0;
    bool shown = session_id && !strcmp(session_id, app.session_id);
    if (shown || !session_id)
    {
        target_add_view(arena, &items, &count, &capacity, app.session_label, app.view);
        for (s32 i = 0; i < app.hidden_count; i++)
        {
            if (!view_has_block(app.view, app.hidden[i].block_id)) // (a view from before it was hidden)
            {
                target_add_hidden(arena, &items, &count, &capacity, app.session_label, app.session_id, &app.hidden[i]);
            }
        }
    }
    if (!shown)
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
        Json **lists = arena_push_array(scratch.arena, Json *, session_count);
        s32 request_count = 0;
        for (s32 i = 0; i < session_count; i++)
        {
            if (!strcmp(sessions[i].id, app.session_id) || (session_id && strcmp(sessions[i].id, session_id) != 0))
            {
                continue; // (the shown one: its view is here)
            }
            Buffer request = {.arena = scratch.arena};
            session_payload(&request, sessions[i].id);
            labels[request_count] = sessions[i].label;
            requests[request_count++] = (char *)request.p;
        }
        rex_call_sync_many(&app.rex, "session.view", requests, request_count, 2000, views);
        rex_call_sync_many(&app.rex, "session.list_blocks", requests, request_count, 2000, lists);
        for (s32 i = 0; i < request_count; i++)
        {
            if (views[i]) // (a session that can't answer is left out)
            {
                target_add_view(arena, &items, &count, &capacity, labels[i], views[i]);
                for (const Json *b = json_first(lists[i], "blocks"); b; b = b->next)
                {
                    HiddenPane hidden;
                    if (hidden_from_block(b, &hidden))
                    {
                        target_add_hidden(arena, &items, &count, &capacity, labels[i],
                                          json_get_str(views[i], "session_id", ""), &hidden);
                    }
                }
                json_free(views[i]);
            }
            json_free(lists[i]);
        }
        scratch_end(scratch);
    }
    *out = items;
    return count;
}

// the one pane of the list a target names: its index, -1 for none, -2 (with an error) for more than one
static s32 target_pane_in(const PaneInfo *items, s32 count, const char *target)
{
    s32 found = -1, matches = 0, digits = (s32)strspn(target, "0123456789");
    s32 number = !target[digits] && digits < 7 ? atoi(target) : 0;
    for (s32 i = 0; i < count; i++)
    {
        if (number && items[i].number == number)
        {
            return i;
        }
        if (target_matches(target, items[i].block_id, items[i].label))
        {
            found = i, matches++;
        }
    }
    if (matches > 1)
    {
        fail("%d buffers are named %s: give the number (:ls shows it)", matches, target);
        return -2;
    }
    return found;
}

// the one pane whose name, title or program has the text in it, as Neovim's :b finds a buffer by part of its name;
// those that begin so first. Its index, -1 for none, -2 (with an error) for more than one.
static s32 target_pane_like(const PaneInfo *items, s32 count, const char *text)
{
    if (!text[strspn(text, "0123456789")])
    {
        return -1; // (a number is a buffer's, not part of a title)
    }
    for (s32 pass = 0; pass < 2; pass++)
    {
        s32 found = -1, matches = 0;
        for (s32 i = 0; i < count; i++)
        {
            const Activity *activity = activity_get(items[i].block_id);
            const char *names[] = {items[i].name, title_own(items[i].block_id), title_get(items[i].block_id),
                                   activity ? activity->program : NULL};
            bool like = false;
            for (s32 k = 0; k < (s32)array_count(names) && !like; k++)
            {
                const char *at = names[k] ? strcasestr(names[k], text) : NULL;
                like = at && (pass || at == names[k]);
            }
            found = like ? i : found, matches += like;
        }
        if (matches > 1)
        {
            fail("%d buffers match %s: more of the name, or the number (:ls shows it)", matches, text);
            return -2;
        }
        if (matches)
        {
            return found;
        }
    }
    return -1;
}

enum
{
    USED_BUFFERS_MAX = 512 // (buffers whose last use is remembered)
};

static UsedBuffer *target_used(const char *block_id)
{
    for (s32 i = 0; i < app.used_buffer_count; i++)
    {
        if (!strcmp(app.used_buffers[i].block_id, block_id))
        {
            return &app.used_buffers[i];
        }
    }
    return NULL;
}

static void target_note_used(const char *block_id)
{
    if (!*block_id)
    {
        return;
    }
    UsedBuffer *used = target_used(block_id);
    if (!used && app.used_buffer_count >= USED_BUFFERS_MAX)
    { // (the one used longest ago gives its place)
        used = app.used_buffers;
        for (s32 i = 1; i < app.used_buffer_count; i++)
        {
            used = app.used_buffers[i].order < used->order ? &app.used_buffers[i] : used;
        }
        copy_text(used->block_id, sizeof used->block_id, block_id);
    }
    if (!used)
    {
        used = arena_array_push(app_arena(), app.used_buffers, app.used_buffer_count, app.used_buffer_capacity);
        copy_text(used->block_id, sizeof used->block_id, block_id);
    }
    used->order = ++app.focus_count;
}

static u64 target_used_order(const char *block_id)
{
    const UsedBuffer *used = target_used(block_id);
    return used ? used->order : 0;
}

static const char *target_previous_buffer(void)
{
    const char *previous = "";
    u64 order = 0;
    for (s32 i = 0; i < app.used_buffer_count; i++)
    { // (one of this session that is still there: it has a pane)
        const UsedBuffer *used = &app.used_buffers[i];
        if (used->order > order && strcmp(used->block_id, app.focused_buffer) != 0 && pane_by_id(used->block_id))
        {
            previous = used->block_id, order = used->order;
        }
    }
    return previous;
}

static s32 target_pane(const char *target, PaneInfo *out)
{
    if (target && !strcmp(target, "#"))
    { // (the pane focused before this one, as Neovim's alternate buffer)
        target = target_previous_buffer();
        if (!*target)
        {
            fail("no buffer was shown before this one");
            return -1;
        }
    }
    ArenaTemp scratch = scratch_begin(NULL);
    PaneInfo *items;
    s32 count = target_pane_list(scratch.arena, app.session_id, &items), found;
    if (target_is_current(target))
    {
        found = -1;
        for (s32 i = 0; i < count && found < 0; i++)
        {
            found = !strcmp(items[i].block_id, app.focused_buffer) ? i : -1;
        }
        if (found < 0)
        {
            fail("no window is focused");
        }
    }
    else
    {
        found = target_pane_in(items, count, target);
        if (found == -1 && !strncmp(target, "block:", 6)) // (a whole id: in any session)
        {
            count = target_pane_list(scratch.arena, NULL, &items);
            found = count < 0 ? -2 : target_pane_in(items, count, target);
        }
        else if (found == -1)
        {
            found = target_pane_like(items, count, target);
        }
        if (found == -1)
        {
            fail("no buffer %s in this session (:ls lists them)", target);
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

static void target_place(const PaneInfo *info, char *out, u64 size)
{
    if (info->hidden)
    {
        snprintf(out, size, "hidden");
    }
    else if (info->tab_named)
    {
        snprintf(out, size, "tab %d (%s)", info->tab_index, info->tab_name);
    }
    else
    {
        snprintf(out, size, "tab %d", info->tab_index);
    }
}
