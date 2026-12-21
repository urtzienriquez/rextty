// Messages, and what goes through the minibuffer (picker.c): prompts, the
// session picker, rextty.ui.select().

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

typedef struct
{
    PromptDone done;
    _Alignas(16) u8 context[UI_CONTEXT_SIZE];
} PromptContext;

static void prompt_on_done(void *context, s32 idx, const char *text, const char *key)
{
    PromptContext *c = context;
    if (c->done)
    {
        c->done(c->context, text);
    }
}

static void prompt_open(const char *label, const char *initial, bool confirm, PromptDone done, const void *context,
                        u64 context_size)
{
    PromptContext c = {.done = done};
    if (context_size > sizeof c.context)
    {
        LOG("prompt: context too large (%" PRIu64 " bytes)", context_size);
        return;
    }
    if (context_size)
    {
        memcpy(c.context, context, context_size);
    }
    PickerOptions o = {.prompt = label, .input = true, .confirm = confirm, .initial = initial};
    picker_open(NULL, 0, &o, prompt_on_done, &c, sizeof c);
}

// ---------------------------------------------------------------------------
// the session picker

static void ui_on_rename_picked(void *context, const char *text)
{
    if (!text || !*text)
    {
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"session_id\":");
    json_quote_str(&b, context);
    buffer_append_text(&b, ",\"label\":");
    json_quote_str(&b, text);
    buffer_append_byte(&b, '}');
    rex_call(&app.rex, "session.set_label", (char *)b.p, NULL, NULL);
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
    if (key && !strcmp(key, "ctrl-x") && id)
    {
        char cmd[160];
        snprintf(cmd, sizeof cmd, "sessionclose %s", id);
        if (command_run(cmd))
        {
            notify_failure(NULL);
        }
    }
    else if (key && !strcmp(key, "ctrl-r") && id)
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
    else if (*query)
    {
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
    // the others first (most likely wanted), this one last
    SessionList l = {arena_push_array(arena, SessionInfo, n), 0};
    for (s32 pass = 0; pass < 2; pass++)
    {
        for (s32 i = 0; i < n; i++)
        {
            if (!strcmp(v[i].id, app.session_id) == (pass == 1))
            {
                l.v[l.n++] = v[i];
            }
        }
    }
    const char **items = arena_push_array(scratch.arena, const char *, n);
    for (s32 i = 0; i < l.n; i++)
    {
        bool cur = !strcmp(l.v[i].id, app.session_id);
        char line[300], agents[96]; // (its agents by state: what works elsewhere shows here, not in the bar)
        activity_session_marks(l.v[i].id, agents, sizeof agents);
        snprintf(line, sizeof line, "%-24s%s%s", l.v[i].label, agents, cur ? "  (current)" : "");
        items[i] = arena_copy_text(scratch.arena, line);
    }
    PickerOptions o = {.prompt = "session ",
                       .hint = "enter switch or create · ctrl-x close · ctrl-r rename",
                       .keys = "ctrl-x,ctrl-r",
                       .keep_order = false,
                       .refresh = "sessions",
                       .arena = arena};
    picker_open(items, l.n, &o, ui_on_session_picked, &l, sizeof l);
    scratch_end(scratch);
}

// ---------------------------------------------------------------------------
// rextty.ui.select() and the other lists

typedef struct
{
    SelectDone done;
    _Alignas(16) u8 context[UI_CONTEXT_SIZE];
} SelectContext;

static void ui_on_selected(void *context, s32 idx, const char *query, const char *key)
{
    SelectContext *c = context;
    c->done(c->context, query ? idx : -1, query);
}

// a list in the minibuffer, with the options given (prompt, keys, refresh)
static s32 ui_select_with(const char **items, s32 n, const PickerOptions *picker_options, SelectDone done,
                          const void *context, u64 context_size)
{
    SelectContext c = {.done = done};
    if (context_size > sizeof c.context)
    {
        LOG("select: context too large (%" PRIu64 " bytes)", context_size);
        return -1;
    }
    if (context_size)
    {
        memcpy(c.context, context, context_size);
    }
    return picker_open(items, n, picker_options, ui_on_selected, &c, sizeof c);
}

static s32 ui_select(const char **items, s32 n, const char *prompt, SelectDone done, const void *context,
                     u64 context_size)
{
    PickerOptions o = {.prompt = prompt && *prompt ? prompt : "> "};
    return ui_select_with(items, n, &o, done, context, context_size);
}

// a list of lines (one choice each) in the minibuffer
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
