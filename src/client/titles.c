// The names shown for panes and tabs: what each pane's program is, the title it set, and the tab's from them.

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

static const char *title_get(const char *block_id)
{
    const Title *t = title_find(block_id);
    return t ? t->title : NULL;
}

static bool app_title_dirty = true;
static void app_title_mark_dirty(void)
{
    app_title_dirty = true;
    app.bar_dirty = true;
}

// A program named like a version ("2.1.345": Claude Code runs from a file named
// after its version) says nothing; the program's own title does better.
static bool title_version_like(const char *s)
{
    bool digit = false;
    for (; *s; s++)
    {
        if (*s >= '0' && *s <= '9')
        {
            digit = true;
        }
        else if (!strchr(".-+_", *s))
        {
            return false;
        }
    }
    return digit;
}

// the tab's name from the foreground program, as the lists name it ("claude"); "" when that is only a version: the
// program's own title instead
static void title_set_program(const char *block_id, const Json *foreground)
{
    char program[64] = "";
    activity_program_name(foreground, program, sizeof program);
    title_set(block_id, title_version_like(program) ? "" : program);
    bufferplugin_update(); // (the buffertype is the program's)
}

typedef struct
{
    char session_id[96], block_id[96];
} TitleAsked;

static void title_on_process(void *context, const Json *payload, const Json *error)
{
    const TitleAsked *asked = context;
    const char *id = asked->block_id;
    const Json *foreground = json_get(payload, "foreground");
    if (json_get_str(foreground, "name", NULL) && !error)
    {
        title_set_program(id, foreground);
        // (its directory, for new shells; the session asked, which may not be the one shown any more)
        activity_event(asked->session_id, id, "process_changed", payload);
        app_title_mark_dirty();
    }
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
        app_title_mark_dirty();
    }
}

static void title_ask(const char *block_id)
{
    TitleAsked asked = {0};
    copy_text(asked.session_id, sizeof asked.session_id, app.session_id);
    copy_text(asked.block_id, sizeof asked.block_id, block_id);
    pane_block_method_with(block_id, "process", "{}", title_on_process, &asked, sizeof asked);
    pane_block_method_with(block_id, "title", "{}", title_on_reply, block_id, strlen(block_id) + 1);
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
    title_ask(block_id);
}

// the names of closed panes go (else they pile up for as long as the session lives)
static void title_forget(const Json *view)
{
    s32 k = 0;
    for (s32 i = 0; i < app.title_count; i++)
    {
        bool keep = view_has_block(view, app.titles[i].block_id) || hidden_has(app.titles[i].block_id);
        for (s32 j = 0; j < app.kept_count && !keep; j++)
        { // (the session gone back to has its names at once)
            keep = !strcmp(app.kept_panes[j]->block_id, app.titles[i].block_id);
        }
        if (keep)
        {
            app.titles[k++] = app.titles[i];
        }
    }
    app.title_count = k;
}

// a pane's name: the one the user gave it (:bufferrename), its program's title, the one rextty gave it, or its
// terminal's own ("shell" if none)
static const char *title_of_block(const char *block_id, char *buf, u64 n)
{
    block_id = view_buffer_of(block_id);
    const char *label = view_block_label(block_id);
    if (label)
    {
        return label;
    }
    const char *t = title_get(block_id);
    if (t && *t)
    {
        return t;
    }
    t = title_own(block_id);
    if (*t)
    {
        return t;
    }
    Pane *pane = pane_by_id(block_id);
    GhosttyString s = {0};
    if (pane && pane->term && ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_TITLE, &s) == GHOSTTY_SUCCESS &&
        s.len)
    {
        snprintf(buf, n, "%.*s", (s32)s.len, (const char *)s.ptr);
        return buf;
    }
    return "shell";
}

static bool tab_has_name(const char *label)
{
    return *label && strncmp(label, "Window ", 7) != 0;
}

static const char *tab_name(const Tab *w, char *buf, u64 n)
{
    if (tab_has_name(w->label))
    {
        return w->label;
    }
    return title_of_block(w->focused, buf, n);
}

// a block of this tab (of the session on screen) needs you
static bool tab_needs_attention(const char *window_id)
{
    if (activity_tab_is_unread(window_id))
    {
        return true;
    }
    for (const Json *l = json_first(view_tab_json(window_id), "layers"); l; l = l->next)
    {
        for (const Json *b = json_first(l, "blocks"); b; b = b->next)
        {
            const Activity *a = activity_get(view_buffer_of(json_get_str(b, "block_id", "")));
            if (a && (a->bell || a->attention))
            {
                return true;
            }
        }
    }
    return false;
}
