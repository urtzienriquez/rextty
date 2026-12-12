// Rex's events: titles and processes of the panes, and every other change the server reports.

static Title *title_entry(const char *block_id)
{
    for (s32 i = 0; i < app.title_count; i++)
    {
        if (!strcmp(app.titles[i].block_id, block_id))
        {
            return &app.titles[i];
        }
    }
    Title *t = arena_array_push(app_arena(), app.titles, app.title_count, app.title_capacity);
    *t = (Title){0};
    copy_text(t->block_id, sizeof t->block_id, block_id);
    return t;
}

static void title_set(const char *block_id, const char *title)
{
    Title *t = title_entry(block_id);
    copy_text(t->title, sizeof t->title, title);
}

static const char *title_own(const char *block_id)
{
    for (s32 i = 0; i < app.title_count; i++)
    {
        if (!strcmp(app.titles[i].block_id, block_id))
        {
            return app.titles[i].own;
        }
    }
    return "";
}

// A tab's name: what runs in its focused pane, and the title that program set. Asked
// once per pane (events keep them current); a tab in the background has no Pane.
static void title_ask_names(const char *block_id)
{
    if (!*block_id)
    {
        return;
    }
    for (s32 i = 0; i < app.title_count; i++)
    {
        if (!strcmp(app.titles[i].block_id, block_id))
        {
            return; // (asked already, or known from events)
        }
    }
    title_entry(block_id);
    pane_block_method_with(block_id, "process", "{}", title_on_process, block_id, strlen(block_id) + 1);
    pane_block_method_with(block_id, "title", "{}", title_on_reply, block_id, strlen(block_id) + 1);
}

// the title a pane's program had already set (later ones come as title_changed)
static void title_on_reply(void *context, const Json *payload, const Json *error)
{
    const char *title = json_get_str(payload, "title", NULL);
    if (title && !error)
    {
        Title *t = title_entry(context);
        if (!t->own[0])
        {
            copy_text(t->own, sizeof t->own, title); // (an event may have come first: it's newer)
        }
        app_on_title();
    }
}

static const char *title_get(const char *block_id)
{
    for (s32 i = 0; i < app.title_count; i++)
    {
        if (!strcmp(app.titles[i].block_id, block_id))
        {
            return app.titles[i].title;
        }
    }
    return NULL;
}

static void event_on_rex(void *context, const Json *ev)
{
    (void)context;
    const char *type = json_get_str(ev, "type", "");
    const Json *pl = json_get(ev, "payload");
    if (!strcmp(type, "session_destroyed"))
    {
        activity_forget_session(json_get_str(pl, "session_id", ""));
        if (!strcmp(json_get_str(pl, "session_id", ""), app.session_id))
        {
            session_gone();
        }
        return;
    }
    if (!strcmp(type, "keymap_changed") || !strcmp(type, "config_reloaded"))
    {
        keymap_on_changed(json_get_str(pl, "hash", NULL));
        return;
    }
    if (!strncmp(type, "client_", 7) && strcmp(type, "client_joined") && strcmp(type, "client_left"))
    {
        Buffer b = {0};
        json_write(&b, ev);
        LOG("event: %.2000s", (char *)b.p);
        buffer_free(&b);
    }
    if (!strcmp(type, "client_prompt_requested"))
    { // an action in Rex's init.lua asks (rex.ui)
        action_on_prompt(pl);
        return;
    }
    if (!strcmp(type, "client_prompt_ended"))
    {
        action_on_prompt_ended(pl);
        return;
    }
    if (!strcmp(type, "client_perform_requested"))
    { // another client (rex do -C rextty ...)
        action_on_perform(pl);
        return;
    }
    if (strcmp(type, "session_event") != 0)
    {
        return;
    }
    const Json *e = json_get(pl, "event");
    const char *et = json_get_str(e, "type", "");
    const Json *ep = json_get(e, "payload");
    if (!strcmp(et, "block_event")) // activity, in every session
    {
        activity_event(json_get_str(pl, "session_id", ""), json_get_str(ep, "block_id", ""),
                       json_get_str(ep, "name", ""), json_get(ep, "payload"));
    }
    if (strcmp(json_get_str(pl, "session_id", ""), app.session_id) != 0)
    {
        return;
    }
    if (!strcmp(et, "session_view_changed"))
    {
        view_request();
    }
    else if (!strcmp(et, "session_destroyed"))
    {
        session_gone();
    }
    else if (!strcmp(et, "block_event"))
    {
        const char *name = json_get_str(ep, "name", "");
        if (!strcmp(name, "process_changed"))
        { // the tab shows the foreground program
            const Json *foreground = json_get(json_get(ep, "payload"), "foreground");
            if (json_get_str(foreground, "name", NULL))
            {
                title_set_program(json_get_str(ep, "block_id", ""), foreground);
                app.bar_dirty = true;
            }
        }
        else if (!strcmp(name, "clipboard_written"))
        { // a program copied text (OSC 52)
            clipboard_on_written(json_get_str(ep, "block_id", ""), json_get(ep, "payload"));
        }
        else if (!strcmp(name, "title_changed"))
        { // the program set its title
            Title *t = title_entry(json_get_str(ep, "block_id", ""));
            copy_text(t->own, sizeof t->own, json_get_str(json_get(ep, "payload"), "title", ""));
            app_on_title();
        }
    }
    else if (!strcmp(et, "block_owner_changed"))
    {
        // another client took a pane: it's theirs until this one is used (app_claim)
        Pane *p = pane_by_id(json_get_str(ep, "block_id", ""));
        const char *owner = json_get_str(ep, "owner", "");
        if (p && strcmp(owner, app.rex.client_id) != 0)
        {
            p->owned = false;
            p->lost = true;
            p->asked_w = p->asked_h = 0;
            p->resize_redraw_until = 0, p->resize_applied = false; // (claimed again: its size goes at once)
        }
    }
}
