// Several windows on one buffer, as Neovim's :split. Rex gives a block one place, so a buffer's own block is in one of
// its windows, and each of the others has a block that only holds the place: a small program that waits, whose label
// names the buffer ("rextty-view block:..."). Rex keeps the labels with the layout, so every rextty finds the same
// windows, after a restart too. Such a window is a Pane with a terminal of its own, a copy that goes on with the
// buffer's stream (Pane.buffer_id, pane_follow): it scrolls, searches and keeps NORMAL mode's cursor by itself.
//
// A buffer that has a window has its own block in one: when that window closes, the block takes the place of another
// of its windows (session.swap_blocks).

#define VIEW_LABEL "rextty-view "

static const char *view_label_buffer(const char *label)
{
    u64 length = strlen(VIEW_LABEL);
    return !strncmp(label, VIEW_LABEL, length) && label[length] ? label + length : NULL;
}

static SecondView *view_second_find(const char *block_id)
{
    for (s32 i = 0; i < app.second_view_count; i++)
    {
        if (!strcmp(app.second_views[i].block_id, block_id))
        {
            return &app.second_views[i];
        }
    }
    return NULL;
}

static bool view_is_second(const char *block_id)
{
    return view_second_find(block_id) != NULL;
}

static const char *view_buffer_of(const char *block_id)
{
    const SecondView *view = view_second_find(block_id);
    return view ? view->buffer_id : block_id;
}

static bool view_tab_shows(const Json *tab, const char *buffer_id)
{
    if (view_tab_has_block(tab, buffer_id))
    {
        return true;
    }
    for (s32 i = 0; i < app.second_view_count; i++)
    {
        const SecondView *view = &app.second_views[i];
        if (!strcmp(view->buffer_id, buffer_id) && view_tab_has_block(tab, view->block_id))
        {
            return true;
        }
    }
    return false;
}

// a second view of a buffer that stays (NULL: none)
static SecondView *view_second_of(const char *buffer_id)
{
    for (s32 i = 0; i < app.second_view_count; i++)
    {
        SecondView *view = &app.second_views[i];
        if (!view->leaves && !strcmp(view->buffer_id, buffer_id))
        {
            return view;
        }
    }
    return NULL;
}

static void views_set(const Json *view)
{
    app.second_view_count = 0;
    const Json *tabs = json_get(view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        const Json *layers = json_get(w, "layers");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
            {
                const char *buffer_id = view_label_buffer(json_get_str(b, "label", ""));
                if (buffer_id)
                {
                    SecondView *second = arena_array_push(app_arena(), app.second_views, app.second_view_count,
                                                          app.second_view_capacity);
                    *second = (SecondView){0};
                    copy_text(second->block_id, sizeof second->block_id, json_get_str(b, "block_id", ""));
                    copy_text(second->buffer_id, sizeof second->buffer_id, buffer_id);
                }
            }
        }
    }
    for (s32 i = 0; i < app.second_view_count;)
    { // (a label can say anything: a window on one that is a window on another, or on this one, would never end)
        if (view_is_second(app.second_views[i].buffer_id))
        {
            app.second_views[i] = app.second_views[--app.second_view_count];
        }
        else
        {
            i++;
        }
    }
}

// a block that only holds a window's place goes (another rextty in the session may have closed it: no error to show)
static void view_close_second(SecondView *view)
{
    view->leaves = true;
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, app.session_id);
    json_kv(&b, "block_id", view->block_id);
    buffer_append_byte(&b, '}');
    rex_call(&app.rex, "block.close", (char *)b.p, NULL, NULL);
    buffer_free(&b);
}

static void views_repair(void)
{
    for (s32 i = 0; i < app.second_view_count; i++)
    {
        SecondView *view = &app.second_views[i];
        if (view->leaves || view_has_block(app.view, view->buffer_id))
        {
            continue;
        }
        if (hidden_has(view->buffer_id))
        {
            hidden_move(&(HiddenMove){view->buffer_id, view->block_id, false, true, 0.5});
            hidden_remove(view->buffer_id);
        }
        view_close_second(view);
    }
}

static const char *view_window_of(const char *buffer_id)
{
    if (!strcmp(buffer_id, app.focused_buffer))
    {
        return app.focused;
    }
    const Pane *found = NULL;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *p = app.panes[i];
        if (!p->in_other_tab && !strcmp(p->buffer_id, buffer_id) && (!found || p->focus_order > found->focus_order))
        {
            found = p;
        }
    }
    return found ? found->block_id : buffer_id;
}

static void view_focus_in_rex(const char *block_id)
{
    session_call_ids("session.focus_block", "block_id", block_id, NULL, NULL);
}

// A buffer's own block and one of its second views change places. The focus goes with a block that has it, so it is
// put back in the window it was in.
static void view_swap(const char *buffer_id, const char *second_id)
{
    Pane *own = pane_by_id(buffer_id), *second = pane_by_id(second_id);
    if (own && second)
    { // (the window the buffer's block comes to keeps its cursor and view)
        if (normal_on_pane(own))
        {
            normal_leave(true);
        }
        normal_place_copy(own, second);
    }
    session_call_ids("session.swap_blocks", "block_id", buffer_id, "other_block_id", second_id);
    if (!strcmp(app.focused, buffer_id) || !strcmp(app.focused, second_id))
    {
        view_focus_in_rex(!strcmp(app.focused, buffer_id) ? second_id : buffer_id);
    }
}

static bool view_leave(const char *block_id)
{
    SecondView *view = view_second_find(block_id);
    if (!view)
    {
        view = view_second_of(block_id);
        if (!view)
        {
            return false;
        }
        view_swap(block_id, view->block_id);
    }
    view_close_second(view);
    return true;
}

static void view_block(Buffer *b, const char *buffer_id)
{
    char label[128];
    snprintf(label, sizeof label, VIEW_LABEL "%s", buffer_id);
    buffer_append_text(b, "{\"flavor\":\"" SHELL_FLAVOR "\"");
    json_kv(b, "label", label);
    buffer_append_text(b, ",\"options\":{\"shell\":\"none\",\"login\":false,\"command\":[\"/bin/sh\",\"-c\","
                          "\"echo 'rextty shows another terminal of this session here'; exec cat\"]}}");
}

static void view_new_second(const char *buffer_id, const char *direction, const char *side)
{
    Buffer b = {0};
    buffer_printf(&b, "\"direction\":\"%s\",\"side\":\"%s\",\"focus\":true", direction, side);
    json_kv(&b, "anchor_id", app.focused);
    buffer_append_text(&b, ",\"layout\":{\"block\":");
    view_block(&b, buffer_id);
    buffer_append_byte(&b, '}');
    session_call("session.new_split", (char *)b.p);
    buffer_free(&b);
}

static void view_show(const char *buffer_id)
{
    if (!strcmp(buffer_id, app.focused_buffer))
    {
        return;
    }
    if (hidden_has(buffer_id) || !app.focused[0])
    {
        hidden_show(buffer_id);
        return;
    }
    view_change_begin();
    const SecondView *window = view_second_find(app.focused);
    if (!window && (window = view_second_of(app.focused)))
    { // (the buffer it shows goes on in its other window, and this one is a second view from now on)
        view_swap(app.focused, window->block_id);
    }
    if (window)
    {
        char label[128];
        snprintf(label, sizeof label, VIEW_LABEL "%s", buffer_id);
        session_call_ids("session.set_block_label", "block_id", window->block_id, "label", label);
    }
    else
    {
        view_new_second(buffer_id, "horizontal", "after");
        hidden_take_out(app.focused);
    }
    view_change_end();
}

static void view_show_beside(const char *buffer_id, const char *direction, const char *side)
{
    if (hidden_has(buffer_id))
    {
        hidden_show_beside(buffer_id, direction, side);
    }
    else
    {
        view_new_second(buffer_id, direction, side);
    }
}

static void view_show_in_tab(const char *buffer_id)
{
    if (hidden_has(buffer_id))
    {
        pane_to_tab_after(buffer_id);
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"focus\":true,\"layout\":{\"block\":");
    view_block(&b, buffer_id);
    buffer_append_byte(&b, '}');
    s32 current = tab_current_index();
    shell_new_tab((char *)b.p, current + 1 < app.tab_count ? app.tabs[current + 1].id : NULL);
    buffer_free(&b);
}

static const char *view_bring_home(const char *block_id)
{
    const SecondView *view = view_second_find(block_id);
    if (!view)
    {
        return block_id;
    }
    view_swap(view->buffer_id, view->block_id);
    return view->buffer_id;
}

static void views_bring_home(const Json *tab)
{
    for (s32 i = 0; i < app.second_view_count; i++)
    {
        const SecondView *view = &app.second_views[i];
        if (view_tab_has_block(tab, view->block_id) && !view_tab_has_block(tab, view->buffer_id))
        {
            view_bring_home(view->block_id);
        }
    }
}
