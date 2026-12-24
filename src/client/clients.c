// The other clients of the Rex server: who they are, :clients, and attaching and leaving.

// a ClientInfo from a client of client.list or session.list_clients
static void clients_read(Arena *arena, const Json *client, ClientInfo *out)
{
    const Json *info = json_get(client, "info"), *principal = json_get(client, "principal");
    *out = (ClientInfo){0};
    copy_text(out->id, sizeof out->id, json_get_str(client, "client_id", ""));
    copy_text(out->name, sizeof out->name, json_get_str(info, "name", ""));
    copy_text(out->version, sizeof out->version, json_get_str(info, "version", ""));
    copy_text(out->kind, sizeof out->kind, json_get_str(info, "kind", ""));
    copy_text(out->platform, sizeof out->platform, json_get_str(info, "platform", ""));
    copy_text(out->label, sizeof out->label, json_get_str(info, "label", ""));
    copy_text(out->user, sizeof out->user, json_get_str(principal, "display", ""));
    copy_text(out->transport, sizeof out->transport, json_get_str(principal, "transport", ""));
    const char *address = json_get_str(principal, "remote_addr", "");
    copy_text(out->address, sizeof out->address, strcmp(address, "@") ? address : ""); // (@: a socket's peer)
    copy_text(out->connected_at, sizeof out->connected_at, json_get_str(client, "connected_at", ""));
    out->lost = !strcmp(json_get_str(client, "connection_state", ""), "lost");
    out->current = !strcmp(out->id, app.rex.client_id);
    const Json *sessions = json_get(client, "session_ids");
    out->session_ids = arena_push_array(arena, const char *, MAX(json_len(sessions), 1));
    for (const Json *s = sessions ? sessions->child : NULL; s; s = s->next)
    {
        if (s->type == J_STR)
        {
            out->session_ids[out->session_count++] = arena_copy_text(arena, s->s);
        }
    }
}

static s32 clients_list(Arena *arena, const char *session_id, ClientInfo **clients)
{
    *clients = NULL;
    char request[160];
    if (session_id && *session_id)
    {
        snprintf(request, sizeof request, "{\"session_id\":\"%s\"}", session_id);
    }
    Json *reply = rex_call_sync(&app.rex, session_id && *session_id ? "session.list_clients" : "client.list",
                                session_id && *session_id ? request : "{}", 3000);
    if (!reply)
    {
        prefix_error("clients: ");
        return -1;
    }
    const Json *list = json_get(reply, "clients");
    *clients = arena_push_array(arena, ClientInfo, MAX(json_len(list), 1));
    s32 count = 0;
    for (const Json *c = list ? list->child : NULL; c; c = c->next)
    {
        ClientInfo *client = &(*clients)[count++];
        clients_read(arena, c, client);
        if (session_id && *session_id && !client->session_count)
        { // (session.list_clients leaves out the sessions: it's this one)
            client->session_ids[client->session_count++] = arena_copy_text(arena, session_id);
        }
    }
    json_free(reply);
    return count;
}

// the names of the clients that joined the server, for the messages when they attach and leave (the events of a
// session give only an id); a full table forgets the oldest
static struct
{
    struct
    {
        char id[96];
        char name[64];
        bool is_cli; // the rex command: it attaches for a moment, for one command
    } items[32];
    s32 count, next;
} clients_names;

static void clients_note(const Json *client)
{
    const char *id = json_get_str(client, "client_id", "");
    const Json *info = json_get(client, "info");
    const char *label = json_get_str(info, "label", ""), *name = json_get_str(info, "name", "");
    if (!*id || (!*label && !*name))
    {
        return;
    }
    s32 slot = -1;
    for (s32 i = 0; i < clients_names.count && slot < 0; i++)
    {
        slot = !strcmp(clients_names.items[i].id, id) ? i : -1;
    }
    if (slot < 0)
    {
        slot = clients_names.count < (s32)array_count(clients_names.items) ? clients_names.count++ : clients_names.next;
        clients_names.next = (slot + 1) % (s32)array_count(clients_names.items);
    }
    copy_text(clients_names.items[slot].id, sizeof clients_names.items[slot].id, id);
    clients_names.items[slot].is_cli = !strcmp(json_get_str(info, "kind", ""), "cli");
    // (a label names the device, the name the program: "studio" over "Rex.app", "rextty" when it is both)
    snprintf(clients_names.items[slot].name, sizeof clients_names.items[slot].name, "%s", *name ? name : label);
    if (*label && *name && strcmp(label, name) != 0)
    {
        snprintf(clients_names.items[slot].name, sizeof clients_names.items[slot].name, "%.28s on %.28s", name, label);
    }
}

static void clients_forget(const char *client_id)
{
    for (s32 i = 0; i < clients_names.count; i++)
    {
        if (!strcmp(clients_names.items[i].id, client_id))
        {
            clients_names.items[i].id[0] = 0;
        }
    }
}

// a client the table knows, or NULL
static const char *clients_name(const char *client_id, bool *is_cli)
{
    for (s32 i = 0; i < clients_names.count; i++)
    {
        if (!strcmp(clients_names.items[i].id, client_id))
        {
            *is_cli = clients_names.items[i].is_cli;
            return clients_names.items[i].name;
        }
    }
    *is_cli = false;
    return "a client";
}

static void clients_on_session(const char *client_id, bool attached, const Json *principal)
{
    bool is_cli;
    const char *name = clients_name(client_id, &is_cli);
    if (!*client_id || !strcmp(client_id, app.rex.client_id) || is_cli)
    { // (the rex command's visit, for `rex send` or `rex session rename`, is no news)
        return;
    }
    const char *user = json_get_str(principal, "display", "");
    if (attached)
    {
        notify(false, "%s attached to this session%s%s%s", name, *user ? " (" : "", user, *user ? ")" : "");
    }
    else
    {
        notify(false, "%s left this session", name);
    }
    AutocmdArgs args = {0};
    copy_text(args.client, sizeof args.client, client_id);
    copy_text(args.name, sizeof args.name, name);
    autocmd_emit_with(attached ? "client_attached" : "client_detached", &args);
}

// :clients's list: the first session of each client, to go to it (in the minibuffer's arena)
typedef struct
{
    const char **session_ids;
    s32 count;
} ClientsPick;

static void clients_on_pick(void *context, s32 index, const char *query, const char *key)
{
    ClientsPick *pick = context;
    if (index < 0 || index >= pick->count || !pick->session_ids[index])
    {
        return;
    }
    clear_error();
    if (strcmp(pick->session_ids[index], app.session_id) != 0 && session_switch(pick->session_ids[index]))
    {
        notify_failure("clients");
    }
}

// every client of the server, this session's first; enter goes to the session of the one chosen
static s32 command_clients(Args *a)
{
    Arena *arena = arena_create(16 * 1024);
    ClientInfo *clients;
    s32 count = clients_list(arena, NULL, &clients);
    if (count < 0)
    {
        arena_release(arena);
        return -1;
    }
    ArenaTemp scratch = scratch_begin(arena);
    SessionInfo *sessions;
    s32 session_count = session_list(scratch.arena, &sessions);
    clear_error(); // (without the sessions' names, their ids)
    const char **lines = arena_push_array(scratch.arena, const char *, MAX(count, 1));
    ClientsPick pick = {arena_push_array(arena, const char *, MAX(count, 1)), 0};
    for (s32 pass = 0; pass < 2; pass++)
    { // (those attached here first)
        for (s32 i = 0; i < count; i++)
        {
            ClientInfo *c = &clients[i];
            bool here = false;
            for (s32 j = 0; j < c->session_count; j++)
            {
                here = here || !strcmp(c->session_ids[j], app.session_id);
            }
            if (here != (pass == 0))
            {
                continue;
            }
            const char *session = c->session_count ? c->session_ids[0] : "";
            for (s32 j = 0; j < session_count && *session; j++)
            {
                session = !strcmp(sessions[j].id, c->session_ids[0]) ? sessions[j].label : session;
            }
            char program[100], where[200];
            snprintf(program, sizeof program, "%s%s%s", *c->name ? c->name : "?", *c->version ? " " : "", c->version);
            snprintf(where, sizeof where, "%.100s%s", c->session_count ? session : "(no session)",
                     c->session_count > 1 ? " and more" : "");
            Buffer row = {.arena = scratch.arena};
            picker_cell(&row, c->current ? "%" : "");
            picker_cell(&row, program);
            picker_cell(&row, *c->platform ? c->platform : c->kind);
            picker_cell(&row, c->user);
            picker_cell(&row, c->transport);
            picker_cell(&row, where);
            picker_cell(&row, c->lost ? "connection lost" : "");
            buffer_append_byte(&row, 0);
            lines[pick.count] = (char *)row.p;
            pick.session_ids[pick.count++] = c->session_count ? c->session_ids[0] : NULL;
        }
    }
    PickerOptions picker_options = {.prompt = "client ",
                                    .keys = {{"<CR>", "go to its session"}},
                                    .keep_order = true,
                                    .titles = "\tprogram\tsystem\tuser\tvia\tsession\tstate",
                                    .arena = arena};
    s32 result = picker_open(lines, pick.count, &picker_options, clients_on_pick, &pick, sizeof pick);
    scratch_end(scratch);
    return result;
}
