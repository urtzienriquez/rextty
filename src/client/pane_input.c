// What is typed or sent into a pane: the parts of Rex's input method (text, a paste, a key), in a queue for each
// pane, one call in flight at a time and the rest batched behind it, so nothing overtakes what was sent before it
// (Rex doesn't order block calls). A pane in another tab or session has its queue too.

// the queue of a pane (made when nothing is queued for it)
static PaneInputQueue *pane_input_queue(const char *session_id, const char *block_id)
{
    for (s32 i = 0; i < app.input_queue_count; i++)
    {
        if (!strcmp(app.input_queues[i].block_id, block_id))
        {
            return &app.input_queues[i];
        }
    }
    PaneInputQueue *queue =
        arena_array_push(app_arena(), app.input_queues, app.input_queue_count, app.input_queue_capacity);
    *queue = (PaneInputQueue){0};
    copy_text(queue->session_id, sizeof queue->session_id, session_id);
    copy_text(queue->block_id, sizeof queue->block_id, block_id);
    return queue;
}

static void pane_input_flush(PaneInputQueue *queue);

static void pane_input_on_written(void *context, const Json *payload, const Json *error)
{
    const char *block_id = context;
    for (s32 i = 0; i < app.input_queue_count; i++)
    {
        PaneInputQueue *queue = &app.input_queues[i];
        if (strcmp(queue->block_id, block_id) != 0)
        {
            continue;
        }
        if (error)
        {
            LOG("input %s: %s", block_id, json_get_str(error, "message", "?"));
        }
        queue->writing = false;
        pane_input_flush(queue);
        if (!queue->writing && !queue->parts.len)
        { // (done: the queue goes, its room with it)
            buffer_free(&queue->parts);
            app.input_queues[i] = app.input_queues[--app.input_queue_count];
        }
        return;
    }
}

// the connection to Rex dropped with a call in flight: what was queued behind it goes too (the call may or may not
// have reached the pane, and keys typed during the outage shouldn't run late, after a reconnect)
static void pane_input_on_dropped(void *context)
{
    const char *block_id = context;
    for (s32 i = 0; i < app.input_queue_count; i++)
    {
        PaneInputQueue *queue = &app.input_queues[i];
        if (!strcmp(queue->block_id, block_id))
        {
            LOG("input %s: the connection dropped, %" PRIu64 " bytes not sent", block_id, (u64)queue->parts.len);
            buffer_free(&queue->parts);
            app.input_queues[i] = app.input_queues[--app.input_queue_count];
            return;
        }
    }
}

// what is queued, as parts of one call of about WRITE_CHUNK bytes at most (at least one part)
static void pane_input_flush(PaneInputQueue *queue)
{
    if (queue->writing || !queue->parts.len)
    {
        return;
    }
    const char *parts = (const char *)queue->parts.p;
    u64 size = 0;
    u64 last = 0; // (where the last part taken starts)
    while (size < queue->parts.len && (size == 0 || size < WRITE_CHUNK))
    { // (whole parts: each ends with a newline, which no JSON string holds)
        const char *end = memchr(parts + size, '\n', queue->parts.len - size);
        last = size;
        size = end ? (u64)(end - parts) + 1 : queue->parts.len;
    }
    static const char enter[] = "{\"key\":\"enter\"}\n";
    if (!strncmp(parts + last, "{\"paste\":", 9) && queue->parts.len - size >= sizeof enter - 1 &&
        !memcmp(parts + size, enter, sizeof enter - 1))
    { // (a paste and the Enter that submits it go in one call)
        size += sizeof enter - 1;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"method\":\"input\"");
    json_kv(&b, "session_id", queue->session_id);
    json_kv(&b, "block_id", queue->block_id);
    buffer_append_text(&b, ",\"args\":{\"parts\":[");
    for (u64 i = 0; i < size; i++)
    {
        buffer_append_byte(&b, parts[i] == '\n' ? (i + 1 < size ? ',' : ']') : parts[i]);
    }
    buffer_append_text(&b, "}}");
    if (!rex_call_with(&app.rex, "block.method", (char *)b.p, pane_input_on_written, pane_input_on_dropped,
                       queue->block_id, strlen(queue->block_id) + 1))
    {
        queue->writing = true;
    }
    else if (b.len > app.rex.max_message)
    {
        notify_failure("not sent: ");
    }
    buffer_free(&b);
    buffer_consume(&queue->parts, size);
}

// the longest prefix of s (at most max) that ends on a UTF-8 boundary
static u64 utf8_cut(const u8 *s, u64 n, u64 max)
{
    if (n <= max)
    {
        return n;
    }
    u64 k = max;
    while (k > 0 && (s[k] & 0xC0) == 0x80)
    {
        k--;
    }
    return k ? k : max;
}

// a part: text sent as it is, a paste ("paste"), or a key as Rex spells it ("key": "ctrl+c")
static void pane_input_add_part(PaneInputQueue *queue, const char *kind, const char *data, u64 n)
{
    watch_on_touched(queue->block_id);
    bool whole = !strcmp(kind, "paste"); // (one paste: the program sees one, as `rex send --submit` gives it)
    do
    { // (text in pieces of WRITE_CHUNK, cut on UTF-8 boundaries)
        u64 piece = whole ? n : utf8_cut((const u8 *)data, n, WRITE_CHUNK);
        buffer_printf(&queue->parts, "{\"%s\":", kind);
        json_quote(&queue->parts, data, piece);
        buffer_append_text(&queue->parts, "}\n");
        data += piece, n -= piece;
    } while (n);
}

static bool pane_input_is_full(const PaneInputQueue *queue)
{
    return !queue || queue->parts.len > (8u << 20); // (the server isn't keeping up)
}

static void pane_scroll_to_bottom(Pane *pane)
{
    if (!pane || !pane->term)
    {
        return;
    }
    bool active = true;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_VIEWPORT_ACTIVE, &active);
    if (active)
    {
        return;
    }
    GhosttyTerminalScrollViewport s = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
    ghostty_terminal_scroll_viewport(pane->term, s);
    pane->dirty = true;
}

static void pane_input_send_to(Pane *pane, const void *data, u64 n)
{
    if (!pane || !n)
    {
        return;
    }
    PaneInputQueue *queue = pane_input_queue(app.session_id, pane->buffer_id);
    if (pane_input_is_full(queue))
    {
        return;
    }
    pane_input_add_part(queue, "text", data, n);
    pane_input_flush(queue);
}

static void pane_input_send(const void *data, u64 n)
{
    Pane *pane = pane_focused();
    pane_scroll_to_bottom(pane);
    pane_input_send_to(pane, data, n);
}

// a key, encoded by Rex for the program's keyboard modes; a character without modifiers (<lt>, <Bar>) is text
static void pane_input_add_key(PaneInputQueue *queue, Key key)
{
    if (!key.mods && key.cp > ' ' && key.cp < KEY_UP && key.cp != KEY_BACKSPACE)
    {
        char character[8];
        pane_input_add_part(queue, "text", character, (u64)utf8_encode((u32)key.cp, character));
        return;
    }
    char name[64];
    key_spelling_name(key_spelling_normalize(key), name, sizeof name);
    pane_input_add_part(queue, "key", name, strlen(name));
}

// a key count times, encoded by Rex for the program's keyboard modes (arrows: its cursor keys' mode)
static void pane_input_send_key(Pane *pane, Key key, s32 count)
{
    PaneInputQueue *queue = pane ? pane_input_queue(app.session_id, pane->buffer_id) : NULL;
    if (!queue || pane_input_is_full(queue))
    {
        return;
    }
    for (s32 i = 0; i < MIN(count, 4096); i++)
    {
        pane_input_add_key(queue, key);
    }
    pane_input_flush(queue);
}

static bool pane_takes_paste(const Pane *pane)
{
    static const char *const without[] = {"sh", "dash", "ash", "busybox", "ksh", "ksh93", "mksh", "csh", "tcsh"};
    return pane->term && pane_mode_on(pane->term, GHOSTTY_MODE_BRACKETED_PASTE) &&
           !normal_walk_program_is(pane, without, array_count(without));
}

// Text typed into a line editor (a shell's): a line break in it is pasted (bracketed: it doesn't run the line), or a
// space where the program can't take a paste.
static void pane_input_type(Pane *pane, const char *text, u64 n)
{
    PaneInputQueue *queue = pane && n ? pane_input_queue(app.session_id, pane->buffer_id) : NULL;
    if (!queue || pane_input_is_full(queue))
    {
        return;
    }
    if (!memchr(text, '\n', n))
    {
        pane_input_add_part(queue, "text", text, n);
    }
    else if (pane_takes_paste(pane))
    {
        pane_input_add_part(queue, "paste", text, n);
    }
    else
    {
        ArenaTemp scratch = scratch_begin(NULL);
        char *flat = arena_push(scratch.arena, n);
        for (u64 i = 0; i < n; i++)
        {
            flat[i] = text[i] == '\n' ? ' ' : text[i];
        }
        pane_input_add_part(queue, "text", flat, n);
        scratch_end(scratch);
    }
    pane_input_flush(queue);
}

// A key between < and >: Neovim's notation (<CR>, <C-c>, <lt>), Rex's spelling (<ctrl+c>, <escape>), or <leader>
// (the leader key itself). False if it names none.
static bool pane_input_parse_key(const char *notation, u64 length, Key *key)
{
    if (length == 3)
    {
        return false; // (<x>: text, as in Neovim)
    }
    if (key_parse(notation, key))
    {
        return true;
    }
    char inner[64];
    snprintf(inner, sizeof inner, "%.*s", (s32)(length - 2), notation + 1);
    if (!strcasecmp(inner, "leader"))
    {
        *key = app.opt.leader;
        return true;
    }
    return strlen(inner) > 1 && key_spelling_parse(inner, key); // (one character: Neovim's notation said no)
}

// the length of the key in notation at text (<CR>, <ctrl+c>, <leader>), with the key; 0 if none starts there
static u64 pane_input_key_at(const char *text, u64 n, Key *key)
{
    const char *close = text[0] == '<' ? memchr(text, '>', n) : NULL;
    char notation[64];
    if (!close || (u64)(close - text) + 2 > sizeof notation)
    {
        return 0;
    }
    u64 length = (u64)(close - text) + 1;
    memcpy(notation, text, length), notation[length] = 0;
    return pane_input_parse_key(notation, length, key) ? length : 0;
}

// text with keys in Neovim's notation ("make<CR>", "<C-c>", "<lt>" for <; Rex's "<ctrl+c>" and "<leader>" too): the
// text between them as text (or a paste), each key as Rex's key; a <...> that names no key is text, as in Neovim
static void pane_input_add_notation(PaneInputQueue *queue, const char *kind, const char *text, u64 n)
{
    u64 run = 0; // (where the text not sent yet starts)
    for (u64 i = 0; i < n; i++)
    {
        Key key;
        u64 length = pane_input_key_at(text + i, n - i, &key);
        if (!length)
        {
            continue;
        }
        if (i > run)
        {
            pane_input_add_part(queue, kind, text + run, i - run);
        }
        pane_input_add_key(queue, key);
        i += length - 1, run = i + 1;
    }
    if (n > run)
    {
        pane_input_add_part(queue, kind, text + run, n - run);
    }
}

static s32 pane_input_send_text(const char *session_id, const char *block_id, const char *text, u64 n,
                                PaneSendOptions how)
{
    PaneInputQueue *queue = pane_input_queue(session_id, block_id);
    if (pane_input_is_full(queue))
    {
        fail("the buffer isn't taking its input");
        return -1;
    }
    const char *kind = how.submit ? "paste" : "text";
    if (how.keys)
    {
        pane_input_add_notation(queue, kind, text, n);
    }
    else if (n)
    {
        pane_input_add_part(queue, kind, text, n);
    }
    if (how.submit)
    {
        pane_input_add_part(queue, "key", "enter", 5);
    }
    if (!strcmp(block_id, app.focused_buffer))
    {
        pane_scroll_to_bottom(pane_focused());
    }
    pane_input_flush(queue);
    return 0;
}

// rextty ends: what wasn't sent goes (the queues are in app_arena(), released after)
static void pane_input_forget(void)
{
    for (s32 i = 0; i < app.input_queue_count; i++)
    {
        buffer_free(&app.input_queues[i].parts);
    }
    app.input_queues = NULL, app.input_queue_count = app.input_queue_capacity = 0;
}
