// Panes: finding them, opening their data streams with tickets, and the block methods that
// reach a pane's program (resizes, claiming the panes this client shows).

static Pane *pane_by_id(const char *block_id)
{
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (!strcmp(app.panes[i]->block_id, block_id))
        {
            return app.panes[i];
        }
    }
    return NULL;
}

static Pane *pane_by_gen(u64 gen)
{
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (app.panes[i]->gen == gen)
        {
            return app.panes[i];
        }
    }
    return NULL;
}

static s32 pane_count_streams(void)
{
    return app.pane_count + app.kept_count;
}

static Pane *pane_stream_at(s32 i)
{
    return i < app.pane_count ? app.panes[i] : app.kept_panes[i - app.pane_count];
}

static s32 pane_count_in_tab(void)
{
    s32 count = 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        count += !app.panes[i]->in_other_tab;
    }
    return count;
}

static void pane_number_new(void)
{
    for (s32 i = 0; i < app.pane_count; i++)
    {
        app.last_pane_number = MAX(app.last_pane_number, app.panes[i]->number);
    }
    for (;;)
    { // (one pass a new pane: they come one by one, or all when a session is first shown)
        Pane *first = NULL;
        for (s32 i = 0; i < app.pane_count; i++)
        {
            Pane *pane = app.panes[i];
            if (!pane->number && !pane_is_second(pane) &&
                (!first || strcmp(pane->block_id, first->block_id) < 0)) // (Rex's ids grow with time)
            {
                first = pane;
            }
        }
        if (!first)
        {
            break;
        }
        first->number = ++app.last_pane_number;
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *own = pane_is_second(app.panes[i]) ? pane_by_id(app.panes[i]->buffer_id) : NULL;
        app.panes[i]->number = own ? own->number : app.panes[i]->number;
    }
}

static Pane *pane_focused(void)
{
    return app.focused[0] ? pane_by_id(app.focused) : NULL;
}

static Pane *pane_at(s32 x, s32 y)
{ // the frontmost pane there
    Pane *best = NULL;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *p = app.panes[i];
        if (x >= p->x && x < p->x + p->w && y >= p->y && y < p->y + p->h && (!best || p->z > best->z))
        {
            best = p;
        }
    }
    return best;
}

// inside a float's frame (its border included)?
static s32 pane_float_at(s32 x, s32 y)
{
    for (s32 i = app.float_count - 1; i >= 0; i--)
    {
        const FloatLayer *f = &app.floats[i];
        if (x >= f->x && x < f->x + f->w && y >= f->y && y < f->y + f->h)
        {
            return i;
        }
    }
    return -1;
}

// Opens a pane's stream. The handshake is waited for: a server that answers none is tried for one pane, not for each,
// and less and less. (A refusal comes at once: the others are tried.)
static void pane_open_paced(Pane *pane, const char *ticket)
{
    static struct
    {
        u64 connection; // the server it was about
        f64 wait_until;
        s32 fails;
    } slow;
    f64 began = time_now_ms();
    if (slow.connection != app.rex.connection)
    {
        slow.connection = app.rex.connection, slow.wait_until = 0, slow.fails = 0;
    }
    if (began < slow.wait_until)
    {
        pane->retry_at = slow.wait_until;
        return;
    }
    if (!pane_open(pane, &app.rex.address, ticket))
    {
        slow.fails = 0;
        return;
    }
    LOG("pane %s: %s", pane->block_id, error_message());
    clear_error();
    f64 now = time_now_ms();
    pane->retry_at = now + 2000; // (app_tick asks for another ticket)
    if (now - began >= PANE_HANDSHAKE_MS / 2)
    {
        slow.fails = MIN(slow.fails + 1, 5);
        slow.wait_until = pane->retry_at = now + (1000 << slow.fails);
    }
}

static void pane_on_ticket(void *context, const Json *payload, const Json *error)
{
    Pane *pane = pane_by_gen(*(const u64 *)context);
    if (!pane)
    {
        return; // (gone meanwhile)
    }
    pane->ticket_pending = false;
    view_switch_note("ticket");
    const char *ticket = json_get_str(payload, "ticket", NULL);
    if (!ticket)
    {
        LOG("data.connect %s: %s", pane->block_id, json_get_str(error, "message", "no ticket"));
        pane->retry_at = time_now_ms() + 2000;
        return;
    }
    pane_open_paced(pane, ticket);
}

static bool pane_needs_stream(const Pane *pane);

static void pane_request_ticket(Pane *pane)
{
    if (app.reconnecting || app.attaching)
    {
        return; // (asked again once reattached, or for the panes bootstrap brought no ticket for)
    }
    if (pane_is_second(pane))
    {
        Pane *own = pane_by_id(pane->buffer_id);
        if (own && pane_needs_stream(own))
        {
            pane_request_ticket(own);
        }
        else if (own)
        {
            pane_follow(pane, own);
        }
        return;
    }
    if (pane->ticket_pending)
    {
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"data_ref_id\":\"terminal\",\"subprotocol\":\"rex.data.terminal.v1\"");
    json_kv(&b, "session_id", app.session_id);
    json_kv(&b, "block_id", pane->block_id);
    buffer_append_byte(&b, '}');
    if (!rex_call_with(&app.rex, "data.connect", (char *)b.p, pane_on_ticket, NULL, &pane->gen, sizeof pane->gen))
    {
        pane->ticket_pending = true;
    }
    buffer_free(&b);
}

static bool pane_needs_stream(const Pane *pane)
{
    return pane->state == PANE_CLOSED && !pane->exited && !pane->ticket_pending && time_now_ms() >= pane->retry_at;
}

// a shown pane's terminal is on its way
static bool pane_shown_is_coming(void)
{
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *pane = app.panes[i];
        if (!pane->in_other_tab && !pane->term && (pane->ticket_pending || pane->state != PANE_CLOSED))
        {
            return true;
        }
    }
    return false;
}

static void pane_open_all(void)
{
    Pane *focused = pane_focused(); // (first: it is the one looked at)
    if (focused && pane_needs_stream(focused))
    {
        pane_request_ticket(focused);
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        if (!pane->in_other_tab && pane_needs_stream(pane))
        {
            pane_request_ticket(pane);
        }
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        app.panes[i]->opens_later = app.panes[i]->in_other_tab && pane_needs_stream(app.panes[i]);
    }
}

static void pane_open_next(void)
{
    if (pane_shown_is_coming())
    {
        return;
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        if (pane->ticket_pending || (pane->state != PANE_CLOSED && pane->state != PANE_LIVE))
        {
            return; // (one at a time: each is a handshake, and all of its history)
        }
    }
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        if (pane->opens_later)
        {
            pane->opens_later = false;
            if (pane_needs_stream(pane))
            {
                pane_request_ticket(pane);
                return;
            }
        }
    }
}

static void pane_block_method_payload(Buffer *b, const char *session_id, const char *block_id, const char *method,
                                      const char *args_json)
{
    buffer_append_text(b, "{\"method\":");
    json_quote_str(b, method);
    json_kv(b, "session_id", session_id);
    json_kv(b, "block_id", block_id);
    buffer_printf(b, ",\"args\":%s}", args_json);
}

// A call of a block method of a pane in any session, waited for: its reply, or NULL with an error.
static Json *pane_block_method_sync(const char *session_id, const char *block_id, const char *method,
                                    const char *args_json, s32 timeout_ms)
{
    Buffer b = {0};
    pane_block_method_payload(&b, session_id, block_id, method, args_json);
    Json *reply = rex_call_sync(&app.rex, "block.method", (char *)b.p, timeout_ms);
    buffer_free(&b);
    return reply;
}

enum
{
    PANE_TEXT_PART = 983040,  // the most Rex gives in one reply (960 KiB)
    PANE_TEXT_MS = 15000,     // the longest it takes in all
    PANE_TEXT_MAX = 16 << 20, // the most read: about 300,000 lines of 50 characters
};

// A pane's text, as Rex's format gives it (lines it wrapped joined again, their trailing spaces gone): the screen,
// or (scrollback) the scrollback and the screen; in out (a Buffer in the caller's arena). 0, or -1 with an error.
static s32 pane_text(const char *session_id, const char *block_id, bool scrollback, Buffer *out)
{
    char args[256];
    snprintf(args, sizeof args, "{%s\"trim\":true,\"unwrap\":true,\"max_bytes\":%d}",
             scrollback ? "" : "\"area\":{\"from\":{\"tag\":\"active\",\"x\":0,\"y\":0}},", PANE_TEXT_PART);
    Json *reply = pane_block_method_sync(session_id, block_id, "format", args, 5000);
    if (!reply)
    {
        return -1;
    }
    buffer_append_text(out, json_get_str(reply, "content", ""));
    s64 id = json_get_int(reply, "id", -1, -1, INT64_MAX); // (more to read: in pieces)
    json_free(reply);
    f64 until = time_now_ms() + PANE_TEXT_MS;
    while (id >= 0 && out->len < PANE_TEXT_MAX)
    {
        if (time_now_ms() >= until)
        {
            fail("the buffer's text didn't come in time");
            return -1;
        }
        snprintf(args, sizeof args, "{\"id\":%" PRId64 ",\"offset\":%" PRIu64 ",\"max_bytes\":%d}", id, (u64)out->len,
                 PANE_TEXT_PART);
        reply = pane_block_method_sync(session_id, block_id, "blob_read", args, 5000);
        if (!reply)
        {
            return -1;
        }
        const char *data = json_get_str(reply, "data", "");
        buffer_append_text(out, data);
        id = json_get_bool(reply, "eof", true) || !*data ? -1 : id;
        json_free(reply);
    }
    return 0;
}

static s32 pane_block_method_with(const char *block_id, const char *method, const char *args_json, RexReply cb,
                                  const void *context, u64 context_size)
{
    Buffer b = {0};
    pane_block_method_payload(&b, app.session_id, block_id, method, args_json);
    s32 result = rex_call_with(&app.rex, "block.method", (char *)b.p, cb, NULL, context, context_size);
    buffer_free(&b);
    return result;
}

// a pane can be squeezed to one column, but its terminal stays at least this wide
// and the pane shows its left part, as Ghostty does with a narrow window: below
// that, shells redraw their prompts over the wrong lines
enum
{
    MIN_TERM_COLS = 12
};

// A pane's size goes to Rex as soon as it changes, so text reflows smoothly while a border moves (keys held, a
// drag, the window resized). Bash at its prompt gets the next size only once it has redrawn for the last one: a
// redraw for an older width that lands after a newer resize climbs the wrong number of rows and leaves a copy of
// the prompt (and pane_prompt_clear_line needs the line as bash drew it). The tick sends what waited.
enum
{
    PANE_RESIZE_REDRAW_MS = 200 // (bash redraws in a few ms; this is for a prompt that never does)
};

// the columns a pane's terminal is given: the pane's, but never fewer than MIN_TERM_COLS nor, while its border moves
// and it is at bash's prompt, than the prompt takes (pane_prompt_columns: below that, every step of a drag would
// leave a copy of it). The pane then shows the terminal's left part. Once the border rests the pane gets its own
// width, so what is typed after a prompt wider than the pane stays in sight.
enum
{
    PANE_RESIZE_REST_MS = 600
};

// A prompt wider than this doesn't hold the terminal wider while a border moves: a program could mark any text as a
// prompt (OSC 133), and ask for a terminal thousands of columns wide.
enum
{
    PANE_MAX_PROMPT_COLUMNS = 255
};

static s32 pane_columns_wanted(Pane *pane)
{
    s32 columns = MAX(pane->w, MIN_TERM_COLS);
    if (time_now_ms() - pane->resized_at < PANE_RESIZE_REST_MS)
    {
        s32 prompt_columns = MIN(pane_prompt_columns(pane), PANE_MAX_PROMPT_COLUMNS);
        columns = MAX(columns, prompt_columns ? prompt_columns + 1 : 0);
    }
    return columns;
}

// The size of a buffer's terminal: what its window has, or the largest of its windows' (as Neovim's :terminal), whose
// smaller ones wrap it at theirs (viewport.c). Two that differ by a cell, as the halves of a split do, have the smaller
// size: all of it fits in both. False: none of them is shown.
static bool pane_size_wanted(Pane *own, s32 *columns, s32 *rows)
{
    s32 window_count = 0, least_columns = INT32_MAX, least_rows = INT32_MAX;
    *columns = *rows = 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        if (pane->w > 0 && pane->h > 0 &&
            (pane == own || (app.second_view_count && !strcmp(pane->buffer_id, own->block_id))))
        {
            s32 wanted = pane_columns_wanted(pane);
            *columns = MAX(*columns, wanted), least_columns = MIN(least_columns, wanted);
            *rows = MAX(*rows, pane->h), least_rows = MIN(least_rows, pane->h);
            window_count++;
        }
    }
    *columns = *columns - least_columns == 1 ? least_columns : *columns;
    *rows = *rows - least_rows == 1 ? least_rows : *rows;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        if (pane == own || (app.second_view_count && !strcmp(pane->buffer_id, own->block_id)))
        {
            bool shares =
                window_count > 1 && pane->w > 0 && pane->h > 0; // (alone, its terminal can be the wider one too)
            pane->rows_cut = shares ? *rows - pane->h : 0, pane->columns_cut = shares ? *columns - pane->w : 0;
        }
    }
    return window_count > 0;
}

static void pane_send_resize(Pane *pane)
{
    f64 now = time_now_ms();
    pane = pane_is_second(pane) ? pane_by_id(pane->buffer_id)
                                : pane; // (the size is the buffer's: one request for its windows)
    if (!pane)
    {
        return;
    }
    if (app.pane_sizes_at)
    {
        return; // (the window may not have its own size yet: app_tick sends them)
    }
    s32 cols, rows;
    if (!pane_size_wanted(pane, &cols, &rows) || pane->lost || now < pane->resize_redraw_until)
    {
        return; // (lost: another client's size, app_claim)
    }
    if (cols == pane->asked_w && rows == pane->asked_h && app.cell_w == pane->asked_cell_w &&
        app.cell_h == pane->asked_cell_h)
    {
        return;
    }
    pane->resize_redraw_until = pane->at_prompt && pane->prompt_redraw_last ? now + PANE_RESIZE_REDRAW_MS : 0;
    pane->resize_applied = false;
    watch_on_touched(pane->block_id); // (it draws itself again: not work)
    pane->asked_w = cols;
    pane->asked_h = rows;
    LOG("pane %s: size %dx%d", pane->block_id, cols, rows);
    pane->asked_cell_w = app.cell_w, pane->asked_cell_h = app.cell_h;
    char args[160];
    if (app.cell_w > 0 && app.cell_h > 0)
    {
        snprintf(args, sizeof args, "{\"columns\":%d,\"rows\":%d,\"cell_width_px\":%d,\"cell_height_px\":%d}", cols,
                 rows, app.cell_w, app.cell_h);
    }
    else
    {
        snprintf(args, sizeof args, "{\"columns\":%d,\"rows\":%d}", cols, rows);
    }
    pane_block_method_with(pane->block_id, "resize", args, NULL, NULL, 0);
}

// Panes another client took come back when this one is used (a key, the mouse, a
// paste, a resize, the window focused): the client in use sets their sizes. Taking
// them back at once instead would have two clients take them from each other forever.
static void app_claim(void)
{
    bool any = false;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (app.panes[i]->lost)
        {
            app.panes[i]->lost = false, any = true;
        }
    }
    if (!any)
    {
        return;
    }
    pane_own_blocks();
    for (s32 i = 0; i < app.pane_count; i++)
    {
        pane_send_resize(app.panes[i]);
    }
}

static void pane_own_blocks(void)
{
    Buffer b = {0};
    s32 n = 0;
    buffer_append_text(&b, "{\"mode\":\"take\"");
    json_kv(&b, "session_id", app.session_id);
    buffer_append_text(&b, ",\"block_ids\":[");
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (app.panes[i]->in_other_tab)
        {
            continue; // (taken when it is shown, so a client showing it keeps its size)
        }
        Pane *pane = pane_is_second(app.panes[i]) ? pane_by_id(app.panes[i]->buffer_id) : app.panes[i];
        if (!pane || pane->owned || pane->lost)
        {
            continue;
        }
        pane->owned = true;
        if (n++)
        {
            buffer_append_byte(&b, ',');
        }
        json_quote_str(&b, pane->block_id);
    }
    buffer_append_text(&b, "]}");
    if (n)
    {
        rex_call(&app.rex, "session.own_block", (char *)b.p, NULL);
    }
    buffer_free(&b);
}

// The pane's directory: what its shell last said (OSC 7: file://host/path, its bytes %-encoded, or
// kitty-shell-cwd://host/path as rextty's bash integration sends it, not encoded), else what Rex last said about its
// program. "" if neither.
static void pane_cwd(Pane *pane, char *buf, u64 n)
{
    buf[0] = 0;
    GhosttyString pwd = {0};
    if (pane && pane->term && ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_PWD, &pwd) == GHOSTTY_SUCCESS &&
        pwd.ptr && pwd.len)
    {
        const char *s = (const char *)pwd.ptr, *end = s + pwd.len;
        const char *scheme_end = memmem(s, pwd.len, "://", 3);
        for (const char *c = s; scheme_end && c < scheme_end; c++)
        { // (a scheme is letters, digits, + - .: "/a://b" is a path)
            if (!isalnum((u8)*c) && *c != '+' && *c != '-' && *c != '.')
            {
                scheme_end = NULL;
            }
        }
        scheme_end = scheme_end != s ? scheme_end : NULL;
        bool encoded = scheme_end == s + 4 && !strncasecmp(s, "file", 4);
        if (scheme_end)
        { // (past the host: libghostty keeps the URL as the shell sent it. Another's: a shell over ssh, not our folder)
            const char *host = scheme_end + 3;
            s = memchr(host, '/', (u64)(end - host));
            if (s && address_is_local(&app.rex.address) && !host_is_here(host, (u64)(s - host)))
            {
                s = NULL;
            }
        }
        u64 k = 0;
        for (; s && s < end && *s && k + 1 < n; s++)
        {
            if (encoded && s[0] == '%' && end - s >= 3 && isxdigit((u8)s[1]) && isxdigit((u8)s[2]))
            {
                char hex[3] = {s[1], s[2], 0};
                buf[k++] = (char)strtol(hex, NULL, 16);
                s += 2;
            }
            else
            {
                buf[k++] = *s;
            }
        }
        buf[k] = 0;
        if (buf[0] == '/' && strlen(buf) == k)
        {
            return;
        }
        buf[0] = 0; // (not a path, or a %00 in it)
    }
    const Activity *a = pane ? activity_get(pane->buffer_id) : NULL; // (what Rex last said about its program)
    if (a && a->cwd[0] == '/')
    {
        copy_text(buf, n, a->cwd);
    }
}
