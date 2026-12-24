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
    *hosts = arena_push_array(arena, ServerHost, (u64)MAX(json_len(list), 1));
    s32 count = 0;
    for (const Json *host = list ? list->child : NULL; host; host = host->next)
    {
        ServerHost *one = &(*hosts)[count];
        copy_text(one->label, sizeof one->label, json_get_str(host, "label", ""));
        const Json *endpoints = json_get(host, "endpoints");
        one->endpoints = arena_push_array(arena, const char *, (u64)MAX(json_len(endpoints), 1));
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

static s32 servers_switch_now(const char *server)
{
    Rex next = {0}; // (a name that is no server's leaves it so)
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
    servers_probe_end(&app.reconnect_probe);
    if (app_attach(NULL, 0))
    { // (connected, but no session came: keep trying, as after a lost connection)
        LOG("rex: attaching to %s: %s", address_name(&app.rex.address), error_message());
        app_start_reconnecting();
        return -1;
    }
    view_relayout();
    app_redraw_all();
    notify(false, "server %s", address_is_local(&app.rex.address) ? "on this machine" : address_name(&app.rex.address));
    autocmd_emit("attached");
    return 0;
}

static bool servers_probe_start(ServerProbe *probe, const char *server)
{
    s32 fds[2];
    if (pipe2(fds, O_CLOEXEC))
    {
        fail("can't make a pipe: %s", strerror(errno));
        return false;
    }
    pid_t pid = fork();
    if (pid == 0)
    { // (only what is safe after fork in a program with threads: GTK's)
        setsid();
        s32 null = open("/dev/null", O_RDWR);
        dup2(null, 0), dup2(null, 1), dup2(fds[1], 2);
        close_range(3, ~0u, 0);
        execl("/proc/self/exe", "rextty", "-S", server, "sessions", (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    if (pid < 0)
    {
        close(fds[0]);
        fail("can't start rextty: %s", strerror(errno));
        return false;
    }
    *probe = (ServerProbe){pid, fds[0]};
    return true;
}

static s32 servers_probe_result(ServerProbe *probe)
{
    s32 status = 0;
    pid_t ended = waitpid(probe->pid, &status, WNOHANG);
    if (ended == 0)
    {
        return 0;
    }
    bool answered = ended > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (!answered)
    {
        char said[512];
        struct pollfd pfd = {probe->error_fd, POLLIN, 0}; // (a program it left could hold the pipe: no waiting)
        s64 size = poll(&pfd, 1, 0) > 0 ? read(probe->error_fd, said, sizeof said - 1) : 0;
        said[MAX(size, 0)] = 0;
        said[strcspn(said, "\n")] = 0;
        text_drop_controls(said);
        const char *reason = !strncmp(said, "rextty: ", 8) ? said + 8 : said;
        fail("%s", *reason ? reason : "no answer");
    }
    close(probe->error_fd);
    *probe = (ServerProbe){0};
    return answered ? 1 : -1;
}

static void servers_probe_end(ServerProbe *probe)
{
    if (probe->pid > 0)
    {
        kill(probe->pid, SIGTERM);
        waitpid(probe->pid, NULL, 0);
        close(probe->error_fd);
    }
    *probe = (ServerProbe){0};
}

static s32 servers_switch(const char *server)
{
    servers_probe_end(&app.switch_probe); // (the last one asked for counts)
    RexAddress address;
    bool local = !server || !server[0] || (!address_parse(server, &address) && address_is_local(&address));
    clear_error(); // (a label of the host list)
    if (local)
    {
        return servers_switch_now(server);
    }
    if (strlen(server) >= sizeof app.switch_server)
    {
        fail("no server of that name");
        return -1;
    }
    copy_text(app.switch_server, sizeof app.switch_server, server);
    if (!servers_probe_start(&app.switch_probe, server))
    {
        return -1;
    }
    notify(false, "connecting to %s…", server);
    return 0;
}

static void servers_tick(f64 now, f64 *wake)
{
    if (!app.switch_probe.pid)
    {
        return;
    }
    // (not while something is typed in the minibuffer: it is about this server)
    s32 result = app.pick.on ? 0 : servers_probe_result(&app.switch_probe);
    if (!result)
    {
        *wake = MIN(*wake, now + SERVER_PROBE_POLL_MS);
        return;
    }
    if (result < 0 || servers_switch_now(app.switch_server))
    {
        notify_failure("server");
    }
}

// how often server_stop lists the sessions again: another client can make one while they are closed
#define SERVER_STOP_PASSES 3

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
            session_payload(&b, sessions[i].id);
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
            session_payload(&b, sessions[i].id);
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
            session_payload(&b, own_session_id);
            rex_call(rex, "session.destroy", (char *)b.p, NULL);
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
    const char **labels; // (in the picker's arena; NULL: this machine)
    s32 count;
} ServerList;

static void servers_on_chosen(void *context, s32 index, const char *query, const char *key)
{
    ServerList *list = context;
    if (index < 0 || index >= list->count)
    {
        return;
    }
    clear_error();
    if (servers_switch(list->labels[index]))
    {
        notify_failure("server");
    }
}

static bool servers_is_current(const char *label)
{
    return label ? !strcasecmp(app.rex.address.label, label) : address_is_local(&app.rex.address);
}

static const char *servers_row(Arena *arena, bool current, const char *name, const char *address)
{
    Buffer row = {.arena = arena};
    picker_cell(&row, current ? "%" : "");
    picker_cell(&row, name);
    picker_cell(&row, address);
    buffer_append_byte(&row, 0);
    return (char *)row.p;
}

static s32 command_servers(Args *a)
{
    Arena *arena = arena_create(4096);
    ServerHost *hosts;
    s32 host_count = servers_list(arena, &hosts);
    const char **rows = arena_push_array(arena, const char *, (u64)host_count + 1);
    ServerList list = {arena_push_array(arena, const char *, (u64)host_count + 1), 0};
    PickerOptions options = {.prompt = "server ",
                             .titles = "\tname\taddress",
                             .note = "rex hosts add: adds one",
                             .keys = {{"<CR>", "attach to it"}},
                             .keep_order = true,
                             .arena = arena};
    for (s32 i = -1; i < host_count; i++)
    {
        const char *label = i < 0 ? NULL : hosts[i].label;
        bool current = servers_is_current(label);
        const char *row =
            servers_row(arena, current, label ? label : "this machine", label ? hosts[i].endpoints[0] : "");
        if (current)
        { // (above the choices)
            options.header = row;
            continue;
        }
        rows[list.count] = row;
        list.labels[list.count++] = label;
    }
    if (!address_is_local(&app.rex.address) && !app.rex.address.label[0])
    { // (reached by an address of its own, not in the list)
        options.header = servers_row(arena, true, "", address_name(&app.rex.address));
    }
    return picker_open(rows, list.count, &options, servers_on_chosen, &list, sizeof list);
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
