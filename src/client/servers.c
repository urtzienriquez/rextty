// Which Rex server rextty is attached to: this machine's, or another one by a label of Rex's host list or by an
// address (rex's -S); :servers, :server and rextty.server.*.

static s32 servers_list(Arena *arena, ServerHost **hosts)
{
    *hosts = NULL;
    // this machine's server: the connection we have when attached to it, else one for the question (`rextty -S`
    // from a shell isn't attached)
    Rex asked = {0};
    Rex *rex = &app.rex;
    bool own = app.session_id[0] && !app.reconnecting && address_is_local(&app.rex.address);
    if (!own)
    {
        RexAddress local;
        if (address_default(&local) || !rex_answers(local.path) || rex_connect(&asked, &local))
        {
            clear_error(); // (no server here: no hosts)
            return 0;
        }
        rex = &asked;
    }
    Json *reply = rex_call_sync(rex, "hosts.list", "{}", 5000);
    if (!own)
    {
        rex_disconnect(&asked);
    }
    if (!reply)
    {
        LOG("hosts.list: %s", error_message());
        clear_error();
        return 0;
    }
    const Json *list = json_get(reply, "hosts");
    s32 count = 0;
    for (const Json *host = list ? list->child : NULL; host; host = host->next)
    {
        count++;
    }
    *hosts = arena_push_array(arena, ServerHost, (u64)MAX(count, 1));
    count = 0;
    for (const Json *host = list ? list->child : NULL; host; host = host->next)
    {
        ServerHost *one = &(*hosts)[count];
        copy_text(one->label, sizeof one->label, json_get_str(host, "label", ""));
        const Json *endpoints = json_get(host, "endpoints");
        for (const Json *e = endpoints ? endpoints->child : NULL; e; e = e->next)
        {
            one->endpoint_count++;
        }
        one->endpoints = arena_push_array(arena, const char *, (u64)MAX(one->endpoint_count, 1));
        one->endpoint_count = 0;
        for (const Json *e = endpoints ? endpoints->child : NULL; e; e = e->next)
        {
            if (e->type == J_STR)
            {
                one->endpoints[one->endpoint_count++] = arena_copy_text(arena, e->s);
            }
        }
        if (one->label[0] && one->endpoint_count)
        {
            count++;
        }
    }
    json_free(reply);
    return count;
}

static s32 servers_connect(Rex *rex, const char *server, bool start_local)
{
    if (!server || !server[0])
    {
        RexAddress local;
        if (address_default(&local))
        {
            return -1;
        }
        if (start_local)
        {
            rex_ensure_server(local.path); // (rex_connect says what's wrong if it still isn't there)
        }
        return rex_connect(rex, &local);
    }
    RexAddress address;
    char parse_error[512] = "";
    bool parsed = !address_parse(server, &address);
    if (!parsed)
    {
        copy_text(parse_error, sizeof parse_error, error_message());
        clear_error();
    }
    if (!parsed || (address.kind == ADDRESS_HTTPS && address.tries))
    { // (a label, as rex reads -S: a value with a port or a scheme is always an address)
        ArenaTemp scratch = scratch_begin(NULL);
        ServerHost *hosts;
        s32 count = servers_list(scratch.arena, &hosts);
        for (s32 i = 0; i < count; i++)
        {
            if (strcasecmp(hosts[i].label, server))
            {
                continue;
            }
            char first_error[512] = "";
            for (s32 j = 0; j < hosts[i].endpoint_count; j++)
            {
                RexAddress one;
                if (!address_parse(hosts[i].endpoints[j], &one))
                {
                    copy_text(one.label, sizeof one.label, hosts[i].label);
                    if (!rex_connect(rex, &one))
                    {
                        scratch_end(scratch);
                        return 0;
                    }
                    address_close(&rex->address);
                }
                if (!first_error[0])
                {
                    copy_text(first_error, sizeof first_error, error_message());
                }
                clear_error();
            }
            scratch_end(scratch);
            fail("%s", first_error);
            return -1;
        }
        scratch_end(scratch);
    }
    if (!parsed)
    {
        fail("%s", parse_error);
        return -1;
    }
    return rex_connect(rex, &address);
}

static s32 servers_switch(const char *server)
{
    Rex next;
    if (servers_connect(&next, server, true))
    {
        address_close(&next.address); // (an ssh forward made for a server that then didn't answer)
        return -1;
    }
    pane_input_forget();
    rex_disconnect(&app.rex);
    address_close(&app.rex.address);
    app.rex = next;
    app.rex.on_event = event_on_rex;
    session_drop_state();
    app.session_id[0] = app.session_label[0] = 0;
    app.reconnecting = false;
    if (app_attach(NULL, 0))
    { // (connected, but no session came: keep trying, as after a lost connection)
        LOG("rex: attaching to %s: %s", address_name(&app.rex.address), error_message());
        app_start_reconnecting();
        return -1;
    }
    view_relayout();
    app_redraw_all();
    notify(false, "server %s", address_is_local(&app.rex.address) ? "on this machine" : address_name(&app.rex.address));
    config_emit("attached");
    return 0;
}

// how often server_stop lists the sessions again: another client can make one while they are closed
#define SERVER_STOP_PASSES 3

static void server_session_payload(Buffer *b, const char *session_id)
{
    buffer_append_text(b, "{\"session_id\":");
    json_quote_str(b, session_id);
    buffer_append_byte(b, '}');
}

static s32 server_stop(Rex *rex)
{
    if (rex->address.kind == ADDRESS_HTTPS || rex->address.kind == ADDRESS_HTTP)
    { // (Rex refuses server.stop over TCP: known before any session is closed)
        fail("Rex stops only from its own machine or over ssh, not over HTTP (%s)", address_name(&rex->address));
        return -1;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    // The session whose pane this program runs in (`rextty serverstop` typed in a pane) goes last: Rex ends the pane's
    // programs with it, us too.
    const char *own_block_id = getenv("REX_BLOCK");
    char own_session_id[96] = "", close_error[512] = "";
    SessionInfo *sessions;
    s32 count = session_list_from(rex, scratch.arena, &sessions), others = MAX(count, 0);
    bool all_closed = count == 0; // (Rex said so of every session listed, but our own)
    for (s32 pass = 0; pass < SERVER_STOP_PASSES && others > 0; pass++)
    {
        for (s32 i = 0; i < count && !rex->ws.closed; i++)
        { // (a connection may only destroy a session it's attached to; its reply has the view)
            Buffer b = {.arena = scratch.arena};
            server_session_payload(&b, sessions[i].id);
            Json *attached = rex_call_sync(rex, "session.attach", (char *)b.p, 10000);
            if (own_block_id && *own_block_id && view_has_block(json_get(attached, "view"), own_block_id))
            {
                copy_text(own_session_id, sizeof own_session_id, sessions[i].id);
            }
            json_free(attached);
            clear_error(); // (gone meanwhile, or told below if it can't be closed)
        }
        all_closed = true;
        for (s32 i = 0; i < count; i++)
        {
            if (!strcmp(sessions[i].id, own_session_id))
            {
                continue;
            }
            Buffer b = {.arena = scratch.arena};
            server_session_payload(&b, sessions[i].id);
            Json *reply = rex_call_sync(rex, "session.destroy", (char *)b.p, 10000);
            all_closed &= reply != NULL;
            json_free(reply);
            take_error(close_error, sizeof close_error); // (told only if the session is still there after)
        }
        count = session_list_from(rex, scratch.arena, &sessions), others = 0;
        for (s32 i = 0; i < count; i++)
        {
            others += strcmp(sessions[i].id, own_session_id) != 0;
        }
    }
    for (s32 i = 0; i < count && others; i++)
    {
        if (strcmp(sessions[i].id, own_session_id))
        { // (fail keeps the first)
            fail("session %s is still open%s%s", sessions[i].label, close_error[0] ? ": " : "", close_error);
        }
    }
    if (count >= 0 && !others)
    {
        if (own_session_id[0])
        { // (not waited for: we may be gone before the reply)
            Buffer b = {.arena = scratch.arena};
            server_session_payload(&b, own_session_id);
            rex_call(rex, "session.destroy", (char *)b.p, NULL, NULL);
        }
        json_free(rex_call_sync(rex, "server.stop", "{}", 10000));
        all_closed = true;
    }
    scratch_end(scratch);
    if (rex->ws.closed)
    {
        clear_error();
        if (all_closed)
        { // (it may close before replying, or end by itself with its last session: rex server run --exit-empty)
            return 0;
        }
        fail("the connection to Rex was lost: some sessions may still be open");
    }
    return error_message()[0] ? -1 : 0;
}

// the list :servers shows (its copy is the picker's context)
typedef struct
{
    ServerHost *hosts; // (in the picker's arena)
    s32 count;
} ServerList;

static void servers_on_chosen(void *context, s32 index, const char *query, const char *key)
{
    ServerList *list = context;
    if (index < 0 || index > list->count)
    {
        return;
    }
    clear_error();
    if (servers_switch(index == 0 ? NULL : list->hosts[index - 1].label))
    {
        notify_failure("server");
    }
}

static bool servers_is_current(const char *label)
{
    return label ? !strcasecmp(app.rex.address.label, label) : address_is_local(&app.rex.address);
}

static s32 command_servers(Args *a)
{
    Arena *arena = arena_create(4096);
    ServerList list = {0};
    list.count = servers_list(arena, &list.hosts);
    const char **names = arena_push_array(arena, const char *, (u64)list.count + 1);
    const char **descs = arena_push_array(arena, const char *, (u64)list.count + 1);
    names[0] = "this machine";
    descs[0] = servers_is_current(NULL) ? "(now)" : "";
    PickerOptions options = {.prompt = "server: ", .keep_order = true, .arena = arena};
    for (s32 i = 0; i < list.count; i++)
    {
        names[i + 1] = list.hosts[i].label;
        bool now = servers_is_current(list.hosts[i].label);
        char desc[600];
        snprintf(desc, sizeof desc, "%s%s", list.hosts[i].endpoints[0], now ? " (now)" : "");
        descs[i + 1] = arena_copy_text(arena, desc);
        options.selected = now ? i + 1 : options.selected;
    }
    if (!address_is_local(&app.rex.address) && !app.rex.address.label[0])
    { // (reached by an address of its own, not in the list)
        char hint[600];
        snprintf(hint, sizeof hint, "now: %s; rex hosts add NAME ADDRESS adds a server to the list",
                 address_name(&app.rex.address));
        options.hint = arena_copy_text(arena, hint);
    }
    else
    {
        options.hint = "enter: attach to it (rex hosts add NAME ADDRESS adds a server to the list)";
    }
    return picker_open_desc(names, descs, list.count + 1, &options, servers_on_chosen, &list, sizeof list);
}

static s32 command_server(Args *a)
{
    const char *server = a->rest && *a->rest ? a->rest : NULL; // (a label may have spaces)
    if (!server)
    {
        notify(false, "server %s",
               address_is_local(&app.rex.address) ? "on this machine" : address_name(&app.rex.address));
        return 0;
    }
    return servers_switch(server);
}

static void servers_complete(void)
{
    ArenaTemp scratch = scratch_begin(NULL);
    ServerHost *hosts;
    s32 count = servers_list(scratch.arena, &hosts);
    for (s32 i = 0; i < count; i++)
    {
        picker_complete_add(hosts[i].label, servers_is_current(hosts[i].label) ? "(now)" : hosts[i].endpoints[0]);
    }
    scratch_end(scratch);
}

static bool servers_refuse_remote(void)
{
    if (address_is_local(&app.rex.address))
    {
        return false;
    }
    fail("not yet on a server on another machine (%s): it needs files or ports of this one",
         address_name(&app.rex.address));
    return true;
}
