// Rex's events: titles and processes of the panes, and every other change the server reports.

static Title *title_find(const char *block_id)
{
    for (s32 i = 0; i < app.title_count; i++)
    {
        if (!strcmp(app.titles[i].block_id, block_id))
        {
            return &app.titles[i];
        }
    }
    return NULL;
}

static Title *title_entry(const char *block_id)
{
    Title *t = title_find(block_id);
    if (!t)
    {
        t = arena_array_push(app_arena(), app.titles, app.title_count, app.title_capacity);
        *t = (Title){0};
        copy_text(t->block_id, sizeof t->block_id, block_id);
    }
    return t;
}

static void title_set(const char *block_id, const char *title)
{
    Title *t = title_entry(block_id);
    copy_text(t->title, sizeof t->title, title);
}

static const char *title_own(const char *block_id)
{
    const Title *t = title_find(block_id);
    return t ? t->own : "";
}

// A tab's name: what runs in its focused pane, and the title that program set. Asked
// once per pane (events keep them current); a tab in the background has no Pane.
static void title_ask_names(const char *block_id)
{
    if (!*block_id || title_find(block_id))
    {
        return; // (asked already, or known from events)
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
    const Title *t = title_find(block_id);
    return t ? t->title : NULL;
}

// a call another client asks rextty to make (client_call_requested): rextty makes none, and says so at once, so the
// caller doesn't wait for it to time out
static void event_decline_call(const Json *payload)
{
    const char *call_id = json_get_str(payload, "call_id", "");
    if (!*call_id)
    {
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"call_id\":");
    json_quote_str(&b, call_id);
    buffer_append_text(&b, ",\"error\":{\"code\":\"not_supported\",\"message\":\"rextty makes no calls for other "
                           "clients\"}}");
    rex_call(&app.rex, "client.reply", (char *)b.p, NULL, NULL);
    buffer_free(&b);
}

// Rex dropped events it had no room to send (event_dropped names the kind): what they would have changed is read
// again, as rex-ox does
static void event_on_dropped(const Json *payload)
{
    const char *kind = json_get_str(payload, "event_type", "");
    const char *session_id = json_get_str(payload, "session_id", "");
    bool here = app.session_id[0] && !strcmp(session_id, app.session_id);
    if (!strcmp(kind, "keymap_changed"))
    {
        keymap_on_changed(NULL);
    }
    else if (!strcmp(kind, "session_created") || !strcmp(kind, "session_destroyed") || !strcmp(kind, "session_moved"))
    {
        picker_refresh("sessions");
        if (app.session_id[0])
        {
            view_request(); // (this one may be the one destroyed)
        }
    }
    else if (here && !strcmp(kind, "block_event"))
    {
        const char *block_id = json_get_str(payload, "block_id", "");
        const char *name = json_get_str(payload, "block_event_name", "");
        if (*block_id && (!strcmp(name, "process_changed") || !strcmp(name, "title_changed")))
        {
            pane_block_method_with(block_id, "process", "{}", title_on_process, block_id, strlen(block_id) + 1);
            pane_block_method_with(block_id, "title", "{}", title_on_reply, block_id, strlen(block_id) + 1);
        }
        else if (!strcmp(name, "ports_changed"))
        {
            picker_refresh("ports");
        }
    }
    else if (here)
    { // (the layout, its tabs' names, the session's name)
        view_request();
        picker_refresh("sessions");
    }
}

// a pane's program changed, or its title (a block_event): what its tab is called. False for another event.
static bool event_on_name(const Json *event)
{
    const char *name = json_get_str(event, "name", ""), *block_id = json_get_str(event, "block_id", "");
    if (!strcmp(name, "process_changed"))
    { // the tab shows the foreground program
        const Json *foreground = json_get(json_get(event, "payload"), "foreground");
        if (json_get_str(foreground, "name", NULL))
        {
            title_set_program(block_id, foreground);
            app.bar_dirty = true;
        }
        return true;
    }
    if (!strcmp(name, "title_changed"))
    { // the program set its title
        Title *t = title_entry(block_id);
        copy_text(t->own, sizeof t->own, json_get_str(json_get(event, "payload"), "title", ""));
        app_on_title();
        return true;
    }
    return false;
}

static void event_on_rex(void *context, const Json *ev)
{
    (void)context;
    const char *type = json_get_str(ev, "type", "");
    const Json *pl = json_get(ev, "payload");
    if (!strcmp(type, "session_destroyed"))
    {
        activity_forget_session(json_get_str(pl, "session_id", ""));
        picker_refresh("sessions");
        if (!strcmp(json_get_str(pl, "session_id", ""), app.kept_session_id))
        {
            session_drop_kept();
        }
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
    if (!strcmp(type, "client_joined") || !strcmp(type, "client_changed"))
    {
        clients_note(json_get(pl, "client"));
        return;
    }
    if (!strcmp(type, "client_left"))
    {
        clients_forget(json_get_str(pl, "client_id", ""));
        return;
    }
    if (!strcmp(type, "event_dropped"))
    {
        event_on_dropped(pl);
        return;
    }
    if (!strcmp(type, "session_created") || !strcmp(type, "session_moved"))
    {
        picker_refresh("sessions");
        return;
    }
    if (!strncmp(type, "client_", 7))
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
    if (!strcmp(type, "client_call_requested"))
    {
        event_decline_call(pl);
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
    if (!strcmp(et, "session_label_changed"))
    {
        picker_refresh("sessions");
    }
    if (!strcmp(et, "block_closed"))
    { // (a hidden pane's end changes no view)
        const char *block_id = json_get_str(ep, "block_id", "");
        activity_forget_pane(block_id);
        if (!strcmp(json_get_str(pl, "session_id", ""), app.session_id))
        {
            hidden_on_closed(block_id);
        }
        return;
    }
    if (strcmp(json_get_str(pl, "session_id", ""), app.session_id) != 0)
    {
        if (!strcmp(et, "session_view_changed") || !strcmp(et, "session_label_changed"))
        {
            activity_session_changed(json_get_str(pl, "session_id", "")); // (the bar's places for its panes)
        }
        else if (!strcmp(et, "block_event") && !strcmp(json_get_str(pl, "session_id", ""), app.kept_session_id))
        {
            event_on_name(ep); // (its tabs' names are right when it is shown again)
        }
        return;
    }
    if (!strcmp(et, "session_view_changed") || !strcmp(et, "session_label_changed"))
    { // (the view has the session's name: the bar shows it)
        view_switch_note("event");
        view_request();
    }
    else if (!strcmp(et, "client_connected") || !strcmp(et, "client_disconnected"))
    { // another client attached to this session, or left it
        clients_on_session(json_get_str(ep, "client_id", ""), !strcmp(et, "client_connected"),
                           json_get(ep, "principal"));
    }
    else if (!strcmp(et, "session_destroyed"))
    {
        session_gone();
    }
    else if (!strcmp(et, "block_event"))
    {
        const char *name = json_get_str(ep, "name", "");
        if (event_on_name(ep))
        {
            return;
        }
        if (!strcmp(name, "clipboard_written"))
        { // a program copied text (OSC 52)
            clipboard_on_written(json_get_str(ep, "block_id", ""), json_get(ep, "payload"));
        }
        else if (!strcmp(name, "ports_changed"))
        { // (an open :ports shows them)
            picker_refresh("ports");
        }
    }
    else if (!strcmp(et, "block_owner_changed"))
    {
        // another client took a pane: it's theirs until this one is used (app_claim)
        Pane *p = pane_by_id(json_get_str(ep, "block_id", ""));
        const char *owner = json_get_str(ep, "owner", "");
        if (p && *owner && strcmp(owner, app.rex.client_id) != 0) // (no owner: this one's, given up in session_keep)
        {
            p->owned = false;
            p->lost = true;
            p->asked_w = p->asked_h = 0;
            p->resize_redraw_until = 0, p->resize_applied = false; // (claimed again: its size goes at once)
        }
    }
}
