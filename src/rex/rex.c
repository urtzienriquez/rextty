

// API revisions this client speaks (checked against the server's in welcome)
#define API_MIN 20
#define API_MAX 40

#ifndef REX_UNIT_SOCKET
#define REX_UNIT_SOCKET "/run/user/%u/rex/server.sock"
#endif

// someone accepts connections on this Unix socket
static bool rex_answers(const char *sock)
{
    bool had_error = error_message()[0] != 0;
    s32 fd = websocket_connect_unix(sock);
    if (fd < 0)
    {
        if (!had_error)
        {
            clear_error(); // (no answer is the answer: an error waiting from before stays)
        }
        return false;
    }
    close(fd);
    return true;
}

// run a program quietly; its exit status (-1 if it couldn't run)
static s32 rex_run_quiet(char *const argv[])
{
    pid_t pid = fork();
    if (pid < 0)
    {
        return -1;
    }
    if (pid == 0)
    {
        process_exec_quiet((const char *const *)argv); // (a server it starts outlives us, outside our terminal)
    }
    s32 st;
    while (waitpid(pid, &st, 0) < 0)
    {
        if (errno != EINTR)
        {
            return -1;
        }
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static bool rex_ensure_server(const char *sock)
{
    RexAddress usual;
    if (getenv("REX_SOCKET") && *getenv("REX_SOCKET"))
    {
        return rex_answers(sock); // (someone else's server: as given)
    }
    if (address_default(&usual) || strcmp(sock, usual.path) || rex_answers(sock))
    {
        return rex_answers(sock);
    }
    // Nobody answers. Usually systemd's rex.socket lost its socket file to a server started
    // outside it (which removed the file when it stopped): restarting the unit makes the file
    // again, and systemd starts the server on the first connection. Without systemd: rex.
    char *systemd[] = {"systemctl", "--user", "restart", "rex.socket", NULL};
    char *rex[] = {"rex", "server", "start", NULL};
    char unit[108]; // (the socket systemd's rex.socket listens on)
    snprintf(unit, sizeof unit, REX_UNIT_SOCKET, (u32)getuid());
    bool via_systemd = !strcmp(sock, unit) && rex_run_quiet(systemd) == 0;
    if (!via_systemd && rex_run_quiet(rex) != 0)
    {
        return false;
    }
    for (s32 i = 0; i < 100; i++)
    { // (up to 10 s)
        if (rex_answers(sock))
        {
            return true;
        }
        usleep(100000);
    }
    return false;
}

// wait for one complete message (text) on the control socket
static Json *rex_receive(Rex *rex, s32 timeout_ms)
{
    f64 deadline = time_now_ms() + timeout_ms;
    for (;;)
    {
        s32 op;
        const u8 *d;
        u64 len;
        if (websocket_next(&rex->ws, &op, &d, &len) == 1)
        {
            if (op != WS_TEXT)
            {
                continue;
            }
            Json *j = json_parse((const char *)d, len);
            if (!j)
            { // (one bad message doesn't end the wait for the next)
                LOG("rex: bad JSON: %.*s", (s32)MIN(len, 200), (const char *)d);
                continue;
            }
            return j;
        }
        if (rex->ws.closed)
        {
            return NULL;
        }
        s32 left = (s32)(deadline - time_now_ms());
        if (left <= 0)
        {
            return NULL;
        }
        struct pollfd pfd = {rex->ws.fd, POLLIN, 0};
        if (poll(&pfd, 1, left) <= 0)
        {
            continue;
        }
        if (websocket_read(&rex->ws) < 0)
        {
            return NULL;
        }
    }
}

static s32 rex_connect_to(Rex *rex, const RexAddress *address)
{
    static u64 connection_count;
    *rex = (Rex){.connection = ++connection_count};
    rex->address = *address; // (kept when it fails too: an ssh forward made meanwhile is in it)
    if (websocket_connect(&rex->ws, &rex->address, "/api/control", "rex.control.v1", 10000))
    {
        return -1;
    }
    Buffer hello = {0};
    buffer_printf(&hello,
                  "{\"type\":\"hello\",\"api_min_revision\":%d,\"api_revision\":%d,"
                  "\"client\":{\"kind\":\"app\",\"platform\":\"linux\",\"name\":\"rextty\",\"version\":\"0.1.0\"}}",
                  API_MIN, API_MAX);
    websocket_send(&rex->ws, WS_TEXT, hello.p, hello.len);
    buffer_free(&hello);
    Json *w = rex_receive(rex, 5000);
    if (!w || strcmp(json_get_str(w, "type", ""), "welcome") != 0)
    {
        if (rex->ws.closed && rex->ws.close_reason[0])
        {
            fail("the Rex server refused rextty: %s", rex->ws.close_reason);
        }
        else
        {
            fail("no welcome from the Rex server");
        }
        json_free(w);
        websocket_close(&rex->ws);
        return -1;
    }
    rex->api_revision = (s32)json_get_int(w, "api_revision", 0, 0, INT32_MAX);
    rex->max_message = (u64)json_get_int(json_get(w, "limits"), "max_message_bytes", 65536, 4096, 1 << 30);
    snprintf(rex->client_id, sizeof rex->client_id, "%s", json_get_str(json_get(w, "client"), "id", ""));
    json_free(w);
    if (rex->api_revision < API_MIN)
    {
        fail("the Rex server's API (revision %d) is too old for rextty", rex->api_revision);
        websocket_close(&rex->ws);
        return -1;
    }
    LOG("rex: connected, api revision %d, client %s", rex->api_revision, rex->client_id);
    return 0;
}

static s32 rex_connect(Rex *rex, const RexAddress *address)
{
    if (!(address->kind == ADDRESS_HTTPS && address->tries))
    {
        return rex_connect_to(rex, address);
    }
    // a bare host, as rex tries it: HTTPS on 443, HTTPS on 7297, then plain HTTP on 7297 where that is safe
    // clang-format off
    static const struct { AddressKind kind; s32 port; } tries[] = {
        {ADDRESS_HTTPS, 443},
        {ADDRESS_HTTPS, ADDRESS_REX_PORT},
        {ADDRESS_HTTP,  ADDRESS_REX_PORT},
    };
    // clang-format on
    char first_error[512] = "";
    for (u64 i = 0; i < array_count(tries); i++)
    {
        RexAddress one = *address;
        one.kind = tries[i].kind;
        one.port = tries[i].port;
        one.tries = one.kind == ADDRESS_HTTP; // (plain HTTP checks where it goes, on every connection)
        if (!rex_connect_to(rex, &one))
        {
            return 0;
        }
        if (!first_error[0])
        {
            copy_text(first_error, sizeof first_error, error_message());
        }
        clear_error();
    }
    rex->address = *address;
    fail("%s", first_error);
    return -1;
}

static void rex_disconnect(Rex *rex)
{
    websocket_close(&rex->ws);
    for (s32 i = 0; i < rex->pending_count; i++)
    {
        RexPending *p = &rex->pending[i];
        if (p->dropped)
        {
            p->dropped(p->context);
        }
    }
    for (s32 i = 0; i < rex->queued_count; i++)
    {
        json_free(rex->queued[i]);
    }
    arena_release(rex->arena);
    rex->arena = NULL;
    rex->connection = 0;
    rex->pending = NULL;
    rex->queued = NULL;
    rex->pending_count = rex->pending_capacity = 0;
    rex->queued_count = rex->queued_capacity = 0;
}

static s64 rex_send_request(Rex *rex, const char *method, const char *payload_json)
{
    s64 id = ++rex->next_id;
    Buffer b = {0};
    buffer_printf(&b, "{\"type\":\"request\",\"id\":\"req-%" PRId64 "\",\"method\":", id);
    json_quote_str(&b, method);
    buffer_append_text(&b, ",\"payload\":");
    buffer_append_text(&b, payload_json && *payload_json ? payload_json : "{}");
    buffer_append_byte(&b, '}');
    if (b.len > rex->max_message)
    {
        fail("%" PRIu64 " KB is more than the server takes at once", b.len / 1024);
        buffer_free(&b);
        return -1;
    }
    s32 r = websocket_send(&rex->ws, WS_TEXT, b.p, b.len);
    buffer_free(&b);
    return r ? -1 : id;
}

static s32 rex_call_with(Rex *rex, const char *method, const char *payload_json, RexReply cb, RexDropped dropped,
                         const void *context, u64 context_size)
{
    if (context_size > REX_CONTEXT_SIZE)
    {
        LOG("rex: %s: context too large (%" PRIu64 " bytes)", method, context_size);
        return -1;
    }
    s64 id = rex_send_request(rex, method, payload_json);
    if (id < 0)
    {
        return -1;
    }
    if (cb)
    {
        if (!rex->arena)
        {
            rex->arena = arena_create(64 * 1024);
        }
        RexPending *p = arena_array_push(rex->arena, rex->pending, rex->pending_count, rex->pending_capacity);
        *p = (RexPending){.id = id, .cb = cb, .dropped = dropped, .context_size = context_size};
        if (context_size)
        {
            memcpy(p->context, context, context_size);
        }
    }
    return 0;
}

static s32 rex_call(Rex *rex, const char *method, const char *payload_json, RexReply cb)
{
    return rex_call_with(rex, method, payload_json, cb, NULL, NULL, 0);
}

static s64 rex_reply_id(const Json *m)
{
    const char *s = json_get_str(m, "id", "");
    return !strncmp(s, "req-", 4) ? strtol(s + 4, NULL, 10) : -1;
}

#define REX_QUEUED_MAX 100000
#define REX_QUEUED_BYTES_MAX (256u << 20)

static void rex_queue_message(Rex *rex, Json *m)
{
    if (!rex->arena)
    {
        rex->arena = arena_create(64 * 1024);
    }
    *arena_array_push(rex->arena, rex->queued, rex->queued_count, rex->queued_capacity) = m;
}

// route a message: a reply to its callback, an event to the handler
static void rex_handle(Rex *rex, Json *m)
{
    const char *type = json_get_str(m, "type", "");
    if (!strcmp(type, "response"))
    {
        s64 id = rex_reply_id(m);
        for (s32 i = 0; i < rex->pending_count; i++)
        {
            if (rex->pending[i].id != id)
            {
                continue;
            }
            RexPending p = rex->pending[i]; // (a copy: the callback may make requests, which move the array)
            rex->pending[i] = rex->pending[--rex->pending_count];
            const Json *e = json_get(m, "error");
            p.cb(p.context, e ? NULL : json_get(m, "payload"), e);
            break;
        }
    }
    else if (!strcmp(type, "event"))
    {
        if (rex->on_event)
        {
            rex->on_event(json_get(m, "payload"));
        }
    }
    json_free(m);
}

// the queued reply to request id, taken out of the queue (NULL: not there)
static Json *rex_take_queued_reply(Rex *rex, s64 id)
{
    for (s32 i = 0; i < rex->queued_count; i++)
    {
        Json *m = rex->queued[i];
        if (!strcmp(json_get_str(m, "type", ""), "response") && rex_reply_id(m) == id)
        {
            memmove(&rex->queued[i], &rex->queued[i + 1], sizeof *rex->queued * (u64)(rex->queued_count - i - 1));
            rex->queued_count--;
            return m;
        }
    }
    return NULL;
}

// the reply to a request sent (its payload), waiting for it until `deadline`; NULL and fail
// A server that said nothing at all during one such wait isn't waited for so long again, until it says something:
// each command would hold the window for seconds.
#define REX_SILENT_MS 250

static Json *rex_wait_reply(Rex *rex, s64 id, const char *method, f64 deadline)
{
    f64 asked_at = time_now_ms();
    u64 heard_before = rex->ws.heard_bytes;
    if (rex->ws.heard_at < rex->silent_since)
    {
        deadline = MIN(deadline, asked_at + REX_SILENT_MS);
    }
    for (;;)
    {
        Json *m = rex_take_queued_reply(rex, id); // (it came while a call inside ours waited)
        s32 left = (s32)(deadline - time_now_ms());
        if (!m)
        {
            m = left > 0 ? rex_receive(rex, left) : NULL;
        }
        if (!m)
        {
            bool silent = rex->ws.heard_at < asked_at;
            if (silent && time_now_ms() - asked_at >= 1000)
            {
                rex->silent_since = asked_at;
            }
            fail(rex->ws.closed ? "the Rex server closed the connection"
                 : silent       ? "%s: the Rex server doesn't answer"
                                : "%s timed out",
                 method);
            return NULL;
        }
        if (strcmp(json_get_str(m, "type", ""), "response") != 0 || rex_reply_id(m) != id)
        {
            rex_queue_message(rex, m); // (not ours: handled after the call)
            if (rex->queued_count > REX_QUEUED_MAX || rex->ws.heard_bytes - heard_before > REX_QUEUED_BYTES_MAX)
            { // (no server has so much to say: its messages would fill the memory)
                shutdown(rex->ws.fd, SHUT_RDWR);
                rex->ws.closed = true;
            }
            continue;
        }
        const Json *e = json_get(m, "error");
        if (e)
        {
            char message[512];
            copy_text(message, sizeof message, json_get_str(e, "message", json_get_str(e, "code", "error")));
            text_drop_controls(message); // (it is shown to the user, on stderr too)
            fail("%s", message);
            json_free(m);
            return NULL;
        }
        // the payload: its tree is the message's, given back when the caller frees it
        Json *payload = (Json *)json_get(m, "payload");
        if (!payload)
        {
            payload = arena_push_struct(m->arena, Json);
            payload->type = J_NULL;
            payload->arena = m->arena;
        }
        return payload;
    }
}

static Json *rex_call_sync(Rex *rex, const char *method, const char *payload_json, s32 timeout_ms)
{
    s64 id = rex_send_request(rex, method, payload_json);
    if (id < 0)
    {
        fail("can't send %s", method);
        return NULL;
    }
    return rex_wait_reply(rex, id, method, time_now_ms() + timeout_ms);
}

static void rex_call_sync_many(Rex *rex, const char *method, const char **payloads, s32 count, s32 timeout_ms,
                               Json **replies)
{
    ArenaTemp scratch = scratch_begin(NULL);
    s64 *ids = arena_push_array(scratch.arena, s64, count);
    for (s32 i = 0; i < count; i++)
    {
        ids[i] = rex_send_request(rex, method, payloads[i]);
    }
    f64 deadline = time_now_ms() + timeout_ms;
    for (s32 i = 0; i < count; i++)
    {
        replies[i] = ids[i] < 0 ? NULL : rex_wait_reply(rex, ids[i], method, deadline);
        clear_error(); // (one that can't answer is NULL, and the rest go on)
    }
    scratch_end(scratch);
}

// the messages already read (a synchronous call can leave some behind it, and
// poll() won't say so: they aren't in the socket any more)
static void rex_drain(Rex *rex)
{
    s32 op;
    const u8 *d;
    u64 len;
    while (websocket_next(&rex->ws, &op, &d, &len) == 1)
    {
        Json *m = op == WS_TEXT ? json_parse((const char *)d, len) : NULL;
        if (m)
        {
            rex_queue_message(rex, m); // (after what a synchronous call queued before it: in order)
        }
    }
    rex_dispatch_queued(rex);
}

static s32 rex_on_readable(Rex *rex)
{
    s32 r = websocket_read(&rex->ws);
    rex_drain(rex);
    return r < 0 || rex->ws.closed ? -1 : 0;
}

static void rex_dispatch_queued(Rex *rex)
{
    // (handlers may queue more by making synchronous calls: take the list. What they queue waits for the next tick: a
    // server that sends an event before each reply would keep us here)
    s32 n = rex->queued_count;
    if (!n)
    {
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    Json **q = arena_push_array(scratch.arena, Json *, n);
    memcpy(q, rex->queued, sizeof *q * (u64)n);
    rex->queued_count = 0;
    u64 connection = rex->connection;
    for (s32 i = 0; i < n; i++)
    {
        if (rex->connection == connection)
        {
            rex_handle(rex, q[i]);
        }
        else
        { // (a handler went to another server: what the one before said isn't the new one's, which may be trusted
            // with more, and whose requests have the same ids)
            json_free(q[i]);
        }
    }
    scratch_end(scratch);
}
