// Messages, and what goes through the minibuffer (picker.c): prompts, the
// session picker, rextty.ui.select().

// the messages so far, for :messages: the last ones, in a ring
typedef struct
{
    time_t at;
    MessageLevel level;
    char text[sizeof app.message];
} MessageNote;
static MessageNote message_notes[200];
static u32 message_note_count; // (all of them: the next goes at this, round the ring)

static void message_note(void)
{
    MessageNote *note = &message_notes[message_note_count++ % array_count(message_notes)];
    note->at = time(NULL);
    note->level = app.message_level;
    copy_text(note->text, sizeof note->text, app.message);
}

// copies messages, a line each, in the order they came (the list's is newest first)
static void messages_copy(void *context, const PickerRows *rows)
{
    u32 newest = *(u32 *)context;
    Buffer text = {0};
    for (s32 i = rows->count - 1; i >= 0; i--)
    {
        buffer_append_text(&text, message_notes[(newest - (u32)rows->indexes[i]) % array_count(message_notes)].text);
        buffer_append_text(&text, i ? "\n" : "");
    }
    frontend_set_clipboard((const char *)text.p, text.len);
    buffer_free(&text);
}

static s32 command_messages(Args *a)
{
    const char *word = command_arg(a, 1);
    if (word && strcmp(word, "clear") != 0)
    {
        fail("messages: clear, or nothing");
        return -1;
    }
    if (word)
    {
        message_note_count = 0;
        return 0;
    }
    Buffer b = {0};
    u32 count = (u32)MIN(message_note_count, array_count(message_notes)), newest = message_note_count - 1;
    for (u32 i = 0; i < count; i++)
    {
        const MessageNote *note = &message_notes[(newest - i) % array_count(message_notes)];
        char at[16] = "";
        struct tm tm;
        if (localtime_r(&note->at, &tm))
        {
            strftime(at, sizeof at, "%H:%M:%S", &tm);
        }
        picker_cell(&b, at);
        picker_cell(&b, note->level == MESSAGE_ERROR ? "error" : note->level == MESSAGE_WARN ? "warning" : "");
        picker_cell(&b, note->text);
        buffer_append_byte(&b, '\n');
    }
    PickerOptions o = {.prompt = "message ",
                       .titles = "time\tlevel\tmessage",
                       .keys = {{"<CR>", "copy it"}},
                       .many = "<CR>",
                       .act = messages_copy,
                       .keep_order = true};
    s32 result = ui_pick_text(b.p ? (char *)b.p : "", b.len, &o, NULL, &newest, sizeof newest);
    buffer_free(&b);
    return result;
}

// a message at a level: plain ones stay 3 s, warnings and errors 6 s
static void notify_message(MessageLevel level, const char *fmt, va_list ap)
{
    vsnprintf(app.message, sizeof app.message, fmt, ap);
    for (char *p = app.message; *p; p++) // (one line)
    {
        if (*p == '\n' || *p == '\t')
        {
            *p = ' ';
        }
    }
    app.message_level = level;
    app.message_agent = 0; // (activity_mark marks its notice an agent's after this)
    app.message_until = time_now_ms() + (level == MESSAGE_INFO ? 3000 : 6000);
    app.bar_dirty = true;
    message_note();
    LOG("%s: %s", level == MESSAGE_ERROR ? "error" : level == MESSAGE_WARN ? "warning" : "message", app.message);
}

static void notify(bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    notify_message(error ? MESSAGE_ERROR : MESSAGE_INFO, fmt, ap);
    va_end(ap);
}

static void notify_warning(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    notify_message(MESSAGE_WARN, fmt, ap);
    va_end(ap);
}

// show the waiting error (errors.h) as an error message, after prefix if given, and take it
static void notify_failure(const char *prefix)
{
    char text[512];
    if (!take_error(text, sizeof text))
    {
        copy_text(text, sizeof text, "failed");
    }
    if (prefix)
    {
        notify(true, "%s: %s", prefix, text);
    }
    else
    {
        notify(true, "%s", text);
    }
}

// ---------------------------------------------------------------------------
// a line of text, or a y/n question: the minibuffer too

static void prompt_open(const char *label, const char *initial, bool confirm, PickDone done, const void *context,
                        u64 context_size)
{
    PickerOptions o = {.prompt = label, .input = true, .confirm = confirm, .initial = initial};
    picker_open(NULL, 0, &o, done, context, context_size);
}

// ---------------------------------------------------------------------------
// the session picker

static void ui_on_rename_picked(void *context, s32 index, const char *text, const char *key)
{
    if (!text || !*text)
    {
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, context);
    json_kv(&b, "label", text);
    buffer_append_byte(&b, '}');
    rex_call(&app.rex, "session.set_label", (char *)b.p, NULL);
    buffer_free(&b);
}

// (in the arena the minibuffer owns)
typedef struct
{
    SessionInfo *v;
    s32 n;
} SessionList;

static void ui_on_session_picked(void *context, s32 idx, const char *query, const char *key)
{
    SessionList *l = context;
    if (!query)
    {
        return; // (cancelled)
    }
    const char *id = idx >= 0 && idx < l->n ? l->v[idx].id : NULL;
    const char *label = idx >= 0 && idx < l->n ? l->v[idx].label : "";
    if (key && !strcmp(key, "<C-r>") && id)
    {
        char q[200];
        snprintf(q, sizeof q, "rename %s: ", label);
        prompt_open(q, label, false, ui_on_rename_picked, id, strlen(id) + 1);
    }
    else if (id)
    {
        if (session_switch(id))
        {
            notify_failure(NULL);
        }
    }
    else if (!key && *query && fuzzy_score(app.session_label, query, NULL, 0) < 0)
    { // (what is typed finds this session, which isn't a choice: stay)
        Buffer cmd = {0};
        buffer_append_text(&cmd, "sessionnew ");
        buffer_append_text(&cmd, query);
        if (command_run((char *)cmd.p))
        {
            notify_failure(NULL);
        }
        buffer_free(&cmd);
    }
}

static bool ui_ask_close_sessions(void *context, const PickerRows *rows, char *question, u64 size)
{
    if (!app.opt.confirm_kill)
    {
        return false;
    }
    const SessionList *l = context;
    ArenaTemp scratch = scratch_begin(NULL);
    const char **labels = arena_push_array(scratch.arena, const char *, rows->count);
    for (s32 i = 0; i < rows->count; i++)
    {
        labels[i] = l->v[rows->indexes[i]].label;
    }
    char names[240];
    picker_names(names, sizeof names, labels, rows->count);
    scratch_end(scratch);
    rows->count == 1 ? snprintf(question, size, "close session %s and its programs?", names)
                     : snprintf(question, size, "close %d sessions (%s) and their programs?", rows->count, names);
    return true;
}

static s32 ui_close_session(const char *id)
{
    return session_close(id, false);
}

static void ui_close_sessions(void *context, const PickerRows *rows)
{
    picker_each(rows, ui_close_session, "closed", "session");
}

static void ui_pick_session(void)
{
    Arena *arena = arena_create(16 * 1024);
    ArenaTemp scratch = scratch_begin(arena);
    SessionInfo *v;
    s32 n = session_list(scratch.arena, &v);
    if (n < 0)
    {
        scratch_end(scratch);
        arena_release(arena);
        notify(true, "can't list the sessions");
        return;
    }
    // the one shown before first: enter goes back to it; this one is above the choices
    SessionList l = {arena_push_array(arena, SessionInfo, n), 0};
    for (s32 pass = 0; pass < 2; pass++)
    {
        for (s32 i = 0; i < n; i++)
        {
            if (strcmp(v[i].id, app.session_id) != 0 && !strcmp(v[i].id, app.previous_session) == (pass == 0))
            {
                l.v[l.n++] = v[i];
            }
        }
    }
    const char **items = arena_push_array(scratch.arena, const char *, l.n + 1); // (the last: the one shown)
    const char **ids = arena_push_array(scratch.arena, const char *, l.n + 1);
    for (s32 i = 0; i <= l.n; i++)
    {
        bool current = i == l.n;
        const char *id = current ? app.session_id : l.v[i].id;
        char agents[96]; // (its agents by state: what works elsewhere shows here, not in the bar)
        activity_session_marks(id, agents, sizeof agents);
        Buffer row = {.arena = scratch.arena};
        picker_cell(&row, current ? "%" : !strcmp(id, app.previous_session) ? "#" : "");
        picker_cell(&row, current ? app.session_label : l.v[i].label);
        picker_cell(&row, agents);
        buffer_append_byte(&row, 0);
        items[i] = (char *)row.p;
        ids[i] = id;
    }
    PickerOptions o = {.prompt = "session ",
                       .header = items[l.n],
                       .titles = "\tname\tagents",
                       .keys = {{"<CR>", "switch to it, or make it"}, {"<C-x>", "close it"}, {"<C-r>", "rename it"}},
                       .many = "<C-x>",
                       .stays = "<C-x>",
                       .returns = "<C-r>",
                       .act = ui_close_sessions,
                       .asks = ui_ask_close_sessions,
                       .ids = ids,
                       .keep_order = false,
                       .refresh = "sessions",
                       .arena = arena};
    picker_open(items, l.n, &o, ui_on_session_picked, &l, sizeof l);
    scratch_end(scratch);
}

// a list of lines (one choice each; with titles, of cells) in the minibuffer
static s32 ui_pick_text(const char *text, u64 len, const PickerOptions *o, PickDone done, const void *context,
                        u64 context_size)
{
    ArenaTemp scratch = scratch_begin(NULL);
    char *copy = arena_push_text(scratch.arena, text ? text : "", len);
    s32 n = 0, capacity = 0;
    const char **items = NULL;
    for (char *line = copy, *next; line && *line; line = next)
    {
        next = strchr(line, '\n');
        if (next)
        {
            *next++ = 0;
        }
        *arena_array_push(scratch.arena, items, n, capacity) = line;
    }
    s32 r = picker_open(items, n, o, done, context, context_size);
    scratch_end(scratch);
    return r;
}
