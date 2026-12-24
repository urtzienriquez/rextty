// The minibuffer, at the bottom of the screen like Emacs's (vertico) or
// Neovim's command line. Everything you type or answer goes there:
//
// - choosing one of a list: type part of it (fuzzy), enter picks;
// - a line of text: the ":" prompt, names, searches. With a completer, the
//   choices for the word at the cursor show below it and tab cycles through
//   them (as in Neovim's wildmenu); up/down go through earlier lines;
// - a y/n question: the first key answers.

// ---------------------------------------------------------------------------
// history: earlier lines, by name (":" commands, searches)

#define MAX_HISTORY 500
static struct
{
    char name[32];
    Arena *arena; // the lines (each added one reads the file again, into a new arena)
    char *line[MAX_HISTORY];
    s32 n;
} picker_histories[4];
static s32 picker_history_count;
static bool picker_history_loaded;

static s32 picker_history_find(const char *name, bool make);
static void picker_history_push(s32 h, const char *line);

// kept between runs, as Neovim's: ~/.local/state/rextty/history, a line each
// ("command<tab>split down"), oldest first
static bool picker_history_path(char *out, u64 n, bool make_dir)
{
    const char *st = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    char dir[700];
    if (st && st[0] == '/')
    {
        snprintf(dir, sizeof dir, "%s/rextty", st);
    }
    else if (home && *home)
    {
        snprintf(dir, sizeof dir, "%s/.local/state/rextty", home);
    }
    else
    {
        return false;
    }
    if (make_dir)
    {
        file_make_dirs(dir, 0700);
    }
    snprintf(out, n, "%s/history", dir);
    return true;
}

// what the file has now (another rextty may have added to it), in place of ours
static void picker_history_load(void)
{
    char path[800], line[4200];
    picker_history_loaded = true;
    if (!picker_history_path(path, sizeof path, false))
    {
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f)
    {
        return;
    }
    for (s32 h = 0; h < picker_history_count; h++)
    {
        arena_release(picker_histories[h].arena);
        picker_histories[h].arena = NULL;
        picker_histories[h].n = 0;
    }
    while (fgets(line, sizeof line, f))
    {
        line[strcspn(line, "\n")] = 0;
        char *tab = strchr(line, '\t');
        if (!tab || !tab[1])
        {
            continue;
        }
        *tab = 0;
        if (strcmp(line, "command") && strcmp(line, "search"))
        { // (a damaged file: its names would take the places of ours)
            continue;
        }
        picker_history_push(picker_history_find(line, true), tab + 1);
    }
    fclose(f);
}

static void picker_history_save(void)
{
    char path[800], tmp[820];
    if (!picker_history_path(path, sizeof path, true))
    {
        return;
    }
    snprintf(tmp, sizeof tmp, "%s.%d", path, (s32)getpid());
    s32 fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); // (commands can hold secrets)
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f)
    {
        if (fd >= 0)
        {
            close(fd);
        }
        return;
    }
    for (s32 h = 0; h < picker_history_count; h++)
    {
        for (s32 i = 0; i < picker_histories[h].n; i++)
        {
            fprintf(f, "%s\t%s\n", picker_histories[h].name, picker_histories[h].line[i]);
        }
    }
    bool written = !ferror(f); // (a full disk: the old history stays, not a cut one)
    if (fclose(f) == 0 && written)
    {
        rename(tmp, path);
    }
    else
    {
        unlink(tmp);
    }
}

static s32 picker_history_find(const char *name, bool make)
{
    if (!name || !*name)
    {
        return -1;
    }
    if (!picker_history_loaded)
    {
        picker_history_load();
    }
    for (s32 i = 0; i < picker_history_count; i++)
    {
        if (!strcmp(picker_histories[i].name, name))
        {
            return i;
        }
    }
    if (!make || picker_history_count == (s32)array_count(picker_histories))
    {
        return -1;
    }
    snprintf(picker_histories[picker_history_count].name, sizeof picker_histories[picker_history_count].name, "%s",
             name);
    picker_histories[picker_history_count].n = 0;
    return picker_history_count++;
}

static void picker_history_add(s32 h, const char *line)
{
    if (h < 0 || !line || !*line)
    {
        return;
    }
    char name[32];
    snprintf(name, sizeof name, "%s", picker_histories[h].name);
    // one rextty at a time between reading the file and writing it (else one's line is lost)
    char path[800];
    s32 lfd = picker_history_path(path, sizeof path, true) ? file_lock(path) : -1;
    picker_history_load(); // (what other rextty's added meanwhile)
    h = picker_history_find(name, true);
    if (h >= 0)
    {
        picker_history_push(h, line);
        picker_history_save();
    }
    if (lfd >= 0)
    {
        close(lfd); // (and the lock with it)
    }
}

static void picker_history_push(s32 h, const char *line)
{
    if (h < 0 || !line || !*line)
    {
        return;
    }
    for (s32 i = 0; i < picker_histories[h].n; i++) // (once: the newest)
    {
        if (!strcmp(picker_histories[h].line[i], line))
        {
            memmove(&picker_histories[h].line[i], &picker_histories[h].line[i + 1],
                    sizeof(char *) * (u64)(picker_histories[h].n - i - 1));
            picker_histories[h].n--;
            break;
        }
    }
    if (picker_histories[h].n == MAX_HISTORY)
    {
        memmove(&picker_histories[h].line[0], &picker_histories[h].line[1], sizeof(char *) * (MAX_HISTORY - 1));
        picker_histories[h].n--;
    }
    if (!picker_histories[h].arena)
    {
        picker_histories[h].arena = arena_create(16 * 1024);
    }
    picker_histories[h].line[picker_histories[h].n++] = arena_copy_text(picker_histories[h].arena, line);
}

static void picker_free_history(void)
{
    for (s32 h = 0; h < picker_history_count; h++)
    {
        arena_release(picker_histories[h].arena);
        picker_histories[h].arena = NULL;
        picker_histories[h].n = 0;
    }
    picker_history_count = 0;
}

// ---------------------------------------------------------------------------
// the choices

static s32 picker_by_score(const void *a, const void *b)
{
    s32 x = *(const s32 *)a, y = *(const s32 *)b;
    if (app.pick.scores[x] != app.pick.scores[y])
    {
        return app.pick.scores[y] - app.pick.scores[x];
    }
    u64 lx = strlen(app.pick.items[x]), ly = strlen(app.pick.items[y]);
    if (lx != ly)
    {
        return lx < ly ? -1 : 1; // (shorter first)
    }
    return x - y;
}

static void picker_clear_items(void)
{
    arena_release(app.pick.items_arena);
    app.pick.items_arena = arena_create(16 * 1024);
    app.pick.header = NULL;
    app.pick.items = app.pick.descs = NULL;
    app.pick.match = app.pick.scores = NULL;
    app.pick.item_count = app.pick.item_capacity = app.pick.match_count = 0;
}

static char *picker_one_line(const char *s)
{
    s = s ? s : "";
    char *c = arena_push_text(app.pick.items_arena, s, strlen(s));
    for (char *p = c; *p; p++)
    {
        if (*p == '\n' || *p == '\t' || *p == '\r')
        {
            *p = ' ';
        }
    }
    return c;
}

// a choice at the end of the list (a list's choices are kept as given: `done` gets the index the caller gave)
static void picker_item_add(const char *word, const char *desc)
{
    if (app.pick.item_count == app.pick.item_capacity)
    { // (the four arrays grow together)
        s32 capacity = app.pick.item_capacity, count = app.pick.item_count;
        app.pick.items =
            arena_array_reserve(app.pick.items_arena, app.pick.items, sizeof *app.pick.items, count, &capacity);
        capacity = app.pick.item_capacity;
        app.pick.descs =
            arena_array_reserve(app.pick.items_arena, app.pick.descs, sizeof *app.pick.descs, count, &capacity);
        capacity = app.pick.item_capacity;
        app.pick.match =
            arena_array_reserve(app.pick.items_arena, app.pick.match, sizeof *app.pick.match, count, &capacity);
        capacity = app.pick.item_capacity;
        app.pick.scores =
            arena_array_reserve(app.pick.items_arena, app.pick.scores, sizeof *app.pick.scores, count, &capacity);
        app.pick.item_capacity = capacity;
    }
    app.pick.items[app.pick.item_count] = picker_one_line(word);
    app.pick.descs[app.pick.item_count++] = desc && *desc ? picker_one_line(desc) : NULL;
}

static void picker_complete_add(const char *word, const char *desc)
{
    if (!app.pick.on || !word)
    {
        return;
    }
    for (s32 i = 0; i < app.pick.item_count; i++) // (a completion once each: the first one's description)
    {
        if (!strcmp(app.pick.items[i], word))
        {
            return;
        }
    }
    picker_item_add(word, desc);
}

static const char *picker_query_text(void)
{
    return app.pick.query.p ? (char *)app.pick.query.p : "";
}

// the choices that match q, best first
static void picker_filter(const char *q)
{
    app.pick.match_count = 0;
    for (s32 i = 0; i < app.pick.item_count; i++)
    {
        app.pick.scores[i] = fuzzy_score(app.pick.items[i], q, NULL, 0);
        if (app.pick.scores[i] >= 0)
        {
            app.pick.match[app.pick.match_count++] = i;
        }
    }
    if (*q && !app.pick.keep_order && app.pick.match_count > 0)
    {
        qsort(app.pick.match, (u64)app.pick.match_count, sizeof *app.pick.match, picker_by_score);
    }
    app.pick.sel = app.pick.input ? -1 : 0; // (input: nothing is chosen until you tab)
    app.pick.top = 0;
    app.pick.dirty = true;
}

static char picker_word_buffer[512];

static const char *picker_current_word(void)
{
    u64 a = MIN(app.pick.word, app.pick.cur), n = MIN(app.pick.cur - a, sizeof picker_word_buffer - 1);
    memcpy(picker_word_buffer, picker_query_text() + a, n);
    picker_word_buffer[n] = 0;
    return picker_word_buffer;
}

static void picker_tell_changed(void)
{
    if (app.pick.changed)
    {
        app.pick.changed(app.pick.context, picker_query_text());
    }
}

// after an edit: new choices (input mode asks the completer), filtered again
static void picker_refilter(void)
{
    app.pick.cycling = false;
    if (!app.pick.input)
    {
        picker_filter(picker_query_text());
        return;
    }
    if (!app.pick.in_history && app.pick.history >= 0)
    {
        app.pick.hpos = picker_histories[app.pick.history].n; // (an edit: up starts again)
    }
    if (app.pick.complete && app.pick.listed && !app.pick.in_history && app.pick.query.len)
    {
        // tab showed the choices: typing in the same word narrows them (none chosen)
        u64 word = app.pick.word;
        picker_clear_items();
        u64 start = app.pick.complete(app.pick.context, picker_query_text(), app.pick.cur);
        if (MIN(start, app.pick.cur) == word)
        {
            app.pick.word = word;
            picker_filter(picker_current_word());
            app.pick.rows = MIN(app.pick.match_count, MAX(app.opt.minibuffer_lines, 1));
            app.pick.dirty = true;
            picker_tell_changed();
            return;
        }
    }
    if (app.pick.complete)
    { // another word (a space, the cursor elsewhere): they go, until tab again
        picker_clear_items();
        app.pick.match_count = app.pick.sel = 0;
        app.pick.rows = 0;
        app.pick.listed = false;
    }
    app.pick.dirty = true;
    picker_tell_changed();
}

static void picker_cursor_to(u64 at)
{
    app.pick.cur = at, app.pick.dirty = true, app.pick.cycling = false;
    if (app.pick.listed)
    {
        picker_refilter(); // (another word: the choices go)
    }
}

static s32 picker_chosen(void)
{
    return app.pick.match_count && app.pick.sel >= 0 ? app.pick.match[app.pick.sel] : -1;
}

// after a key or typed text: tell `moved` if another item is chosen now
static void picker_tell_moved(void)
{
    s32 chosen = picker_chosen();
    if (app.pick.on && app.pick.moved && chosen >= 0 && chosen != app.pick.moved_item)
    {
        app.pick.moved_item = chosen;
        app.pick.moved(app.pick.context, chosen);
    }
}

#define PICKER_COLUMNS 8
#define PICKER_CELL_WIDTH 40 // (at most, of a column that isn't the last)

static void picker_cell(Buffer *row, const char *text)
{
    u64 start = row->len;
    buffer_append_text(row, text);
    for (u64 i = start; i < row->len; i++)
    {
        row->p[i] = row->p[i] == '\t' ? ' ' : row->p[i]; // (a tab ends the cell)
    }
    buffer_append_byte(row, '\t');
}

static char *picker_align(Arena *arena, const char **rows, s32 count, const char *titles)
{
    ArenaTemp scratch = scratch_begin(arena);
    const char **cells = arena_push_array(scratch.arena, const char *, (count + 1) * PICKER_COLUMNS);
    s32 widths[PICKER_COLUMNS] = {0}, last = 0;
    for (s32 i = 0; i <= count; i++) // (the titles after the rows)
    {
        char *rest = arena_copy_text(scratch.arena, i < count ? rows[i] : titles);
        for (s32 k = 0; k < PICKER_COLUMNS; k++)
        {
            const char *cell = strsep(&rest, "\t");
            cells[i * PICKER_COLUMNS + k] = cell ? cell : "";
            s32 width = MIN(screen_text_columns(cell ? cell : ""), PICKER_CELL_WIDTH);
            if (i < count || widths[k]) // (a title alone makes no column)
            {
                widths[k] = MAX(widths[k], width);
                last = widths[k] ? MAX(last, k) : last;
            }
        }
    }
    char *shown_titles = NULL;
    for (s32 i = 0; i <= count; i++)
    {
        Buffer row = {.arena = arena};
        for (s32 k = 0; k <= last; k++)
        {
            const char *cell = cells[i * PICKER_COLUMNS + k];
            if (k == last)
            {
                buffer_append_text(&row, cell);
            }
            else if (widths[k])
            {
                draw_text_cell(&row, cell, widths[k]);
                buffer_append_text(&row, "  ");
            }
        }
        buffer_append_byte(&row, 0);
        *(i < count ? &rows[i] : (const char **)&shown_titles) = (char *)row.p;
    }
    scratch_end(scratch);
    return titles ? shown_titles : NULL;
}

static s32 picker_start(const char *const *items, const char *const *descs, s32 n, const PickerOptions *o,
                        PickDone done, const void *context, u64 context_size);

// (descs: dim text after each item, or NULL)
static s32 picker_open_desc(const char *const *items, const char *const *descs, s32 n, const PickerOptions *o,
                            PickDone done, const void *context, u64 context_size)
{
    if (context_size > PICKER_CONTEXT_SIZE)
    {
        LOG("picker: context too large (%" PRIu64 " bytes)", context_size);
        arena_release(o ? o->arena : NULL);
        return -1;
    }
    if (!app.pick.on)
    {
        return picker_start(items, descs, n, o, done, context, context_size);
    }
    // Closing the open picker runs its callback, which may free the list items points
    // into (a picker opened again while it's open): take a copy first.
    ArenaTemp scratch = scratch_begin(NULL);
    char **copy = arena_push_array(scratch.arena, char *, 2 * n);
    for (s32 i = 0; i < n; i++)
    {
        copy[i] = arena_copy_text(scratch.arena, items[i]);
        copy[n + i] = descs ? arena_copy_text(scratch.arena, descs[i]) : NULL;
    }
    u8 context_copy[PICKER_CONTEXT_SIZE];
    if (context_size)
    {
        memcpy(context_copy, context, context_size);
    }
    picker_close();
    s32 r = picker_start((const char *const *)copy, descs ? (const char *const *)copy + n : NULL, n, o, done,
                         context_copy, context_size);
    scratch_end(scratch);
    return r;
}

static s32 picker_open(const char *const *items, s32 n, const PickerOptions *o, PickDone done, const void *context,
                       u64 context_size)
{
    return picker_open_desc(items, NULL, n, o, done, context, context_size);
}

static s32 picker_start(const char *const *items, const char *const *descs, s32 n, const PickerOptions *o,
                        PickDone done, const void *context, u64 context_size)
{
    picker_close();
    app.pick.on = true;
    snprintf(app.pick.prompt, sizeof app.pick.prompt, "%s", o && o->prompt ? o->prompt : "> ");
    snprintf(app.pick.note, sizeof app.pick.note, "%s", o && o->note ? o->note : "");
    snprintf(app.pick.badge, sizeof app.pick.badge, "%s", o && o->badge ? o->badge : "");
    snprintf(app.pick.refresh, sizeof app.pick.refresh, "%s", o && o->refresh ? o->refresh : "");
    app.pick.keep_order = o && o->keep_order;
    for (s32 i = 0; o && i < PICKER_MAX_KEYS; i++)
    {
        app.pick.keys[i] = o->keys[i];
    }
    app.pick.input = o && (o->input || o->confirm);
    app.pick.confirm = o && o->confirm;
    app.pick.complete = o ? o->complete : NULL;
    app.pick.changed = NULL; // (set below: nothing has changed yet)
    app.pick.history = picker_history_find(o ? o->history : NULL, true);
    app.pick.hpos = app.pick.history >= 0 ? picker_histories[app.pick.history].n : 0;
    picker_clear_items();
    app.pick.done = done;
    app.pick.owned = o ? o->arena : NULL;
    app.pick.context_size = context_size;
    if (context_size)
    {
        memcpy(app.pick.context, context, context_size);
    }
    for (s32 i = 0; i < n; i++)
    {
        picker_item_add(items[i] ? items[i] : "", descs ? descs[i] : NULL);
    }
    app.pick.header = o && o->header ? picker_one_line(o->header) : NULL;
    app.pick.rows = app.pick.input ? 0 : MIN(app.pick.item_count, MAX(app.opt.minibuffer_lines, 1));
    app.pick.titles = o && o->titles ? picker_one_line(o->titles) : NULL;
    app.pick.rows += (app.pick.header ? 1 : 0) + (app.pick.titles ? 1 : 0);
    buffer_clear(&app.pick.query);
    buffer_reserve(&app.pick.query, 0);
    if (o && o->initial)
    {
        buffer_append_text(&app.pick.query, o->initial);
    }
    app.pick.cur = app.pick.query.len;
    app.pick.word = 0;
    picker_refilter();
    for (s32 i = 0; o && o->selected > 0 && app.pick.keep_order && i < app.pick.match_count; i++)
    {
        if (app.pick.match[i] == o->selected)
        {
            app.pick.sel = i;
        }
    }
    app.pick.changed = o ? o->changed : NULL;
    app.pick.moved = o ? o->moved : NULL;
    app.pick.moved_item = picker_chosen();
    app.layout_dirty = true;
    return 0;
}

// end it: done runs after the minibuffer is gone (it may open another)
static void picker_finish(s32 idx, const char *query, const char *key)
{
    if (!app.pick.on)
    {
        return;
    }
    PickDone done = app.pick.done;
    Arena *owned = app.pick.owned;
    _Alignas(16) u8 context[PICKER_CONTEXT_SIZE]; // (copies: done may open the minibuffer again)
    memcpy(context, app.pick.context, app.pick.context_size);
    ArenaTemp scratch = scratch_begin(owned);
    char *q = arena_copy_text(scratch.arena, query);
    char k[32];
    snprintf(k, sizeof k, "%s", key ? key : "");
    if (q && app.pick.input && !app.pick.confirm)
    {
        picker_history_add(app.pick.history, q);
    }
    arena_release(app.pick.items_arena);
    buffer_free(&app.pick.query);
    buffer_free(&app.pick.typed);
    app.pick = (Picker){.history = -1};
    app.layout_dirty = app.bar_dirty = true;
    if (done)
    {
        done(context, idx, q, key ? k : NULL);
    }
    arena_release(owned);
    scratch_end(scratch);
}

// closed without a choice: its callback is told so (cancelled)
static void picker_close(void)
{
    picker_finish(-1, NULL, NULL); // (nothing open: nothing)
}

static void picker_refresh(const char *command)
{
    app.pick.refresh_due = app.pick.refresh_due || (app.pick.on && !strcmp(app.pick.refresh, command));
}

// (once a tick, however many events said so: a list can ask the server, and wait for it. What was typed stays, and
// the item chosen, wherever it is now)
static void picker_refresh_tick(void)
{
    if (!app.pick.on || !app.pick.refresh_due)
    {
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    char *command = arena_copy_text(scratch.arena, app.pick.refresh);
    s32 item = picker_chosen();
    char *item_text = item >= 0 ? arena_copy_text(scratch.arena, app.pick.items[item]) : NULL;
    char *query = arena_push(scratch.arena, app.pick.query.len + 1);
    memcpy(query, app.pick.query.p, app.pick.query.len);
    u64 query_size = app.pick.query.len;
    s32 chosen = app.pick.sel;
    bool help = app.pick.help;
    picker_close(); // (first: its callback frees what the list it made points to)
    clear_error();
    if (command_run(command))
    {
        LOG("%s: %s", command, error_message());
        clear_error();
    }
    else if (app.pick.on && !strcmp(app.pick.refresh, command))
    {
        picker_text(query, query_size);
        app.pick.sel = MAX(0, MIN(chosen, app.pick.match_count - 1));
        for (s32 i = 0; item_text && i < app.pick.match_count; i++)
        {
            if (!strcmp(app.pick.items[app.pick.match[i]], item_text))
            {
                app.pick.sel = i;
                break;
            }
        }
        app.pick.help = help;
    }
    scratch_end(scratch);
}

// ---------------------------------------------------------------------------
// editing

static u64 picker_previous_char(u64 i)
{
    if (!i)
    {
        return 0;
    }
    i--;
    while (i > 0 && (app.pick.query.p[i] & 0xC0) == 0x80)
    {
        i--;
    }
    return i;
}

static u64 picker_next_char(u64 i)
{
    if (i >= app.pick.query.len)
    {
        return app.pick.query.len;
    }
    i++;
    while (i < app.pick.query.len && (app.pick.query.p[i] & 0xC0) == 0x80)
    {
        i++;
    }
    return i;
}

static void picker_replace(u64 a, u64 b, const char *s, u64 n)
{ // text[a, b) = s
    Buffer *t = &app.pick.query;
    buffer_reserve(t, n);
    memmove(t->p + a + n, t->p + b, t->len - b);
    memcpy(t->p + a, s, n);
    t->len = t->len - (b - a) + n;
    t->p[t->len] = 0;
    app.pick.cur = a + n;
}

static void picker_delete_range(u64 a, u64 b)
{
    picker_replace(a, b, "", 0);
    picker_refilter();
}

static void picker_text(const char *s, u64 n)
{
    if (!app.pick.on || app.pick.confirm)
    {
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    char *line = arena_push_text(scratch.arena, s, n);
    for (char *c = line; *c; c++) // (one line)
    {
        if (*c == '\n' || *c == '\r' || *c == '\t')
        {
            *c = ' ';
        }
    }
    picker_replace(app.pick.cur, app.pick.cur, line, strlen(line));
    scratch_end(scratch);
    picker_refilter();
    picker_tell_moved();
}

static void picker_set_text(const char *s)
{
    buffer_clear(&app.pick.query);
    buffer_reserve(&app.pick.query, 0);
    buffer_append_text(&app.pick.query, s);
    app.pick.cur = app.pick.query.len;
    picker_refilter();
}

// ---------------------------------------------------------------------------
// the keys: what each does is here once, for picker_key and for <F1>

typedef enum
{
    PICKER_NOTHING,
    PICKER_ENTER,
    PICKER_CANCEL,
    PICKER_NEXT,
    PICKER_PREVIOUS,
    PICKER_PAGE_DOWN,
    PICKER_PAGE_UP,
    PICKER_FIRST,
    PICKER_LAST,
    PICKER_COMPLETE_NEXT,
    PICKER_COMPLETE_PREVIOUS,
    PICKER_CHOICE_NEXT, // (of the choices tab showed; with none shown, through history)
    PICKER_CHOICE_PREVIOUS,
    PICKER_HISTORY_NEXT,
    PICKER_HISTORY_PREVIOUS,
    PICKER_DELETE_LINE,
    PICKER_DELETE_WORD,
    PICKER_DELETE_BEFORE,
    PICKER_DELETE_AFTER,
    PICKER_LEFT,
    PICKER_RIGHT,
    PICKER_START,
    PICKER_END,
    PICKER_HELP,
} PickerCommand;

enum
{ // where a key works
    PICKER_IN_LIST = 1,
    PICKER_IN_LINE = 2,
    PICKER_IN_ALL = PICKER_IN_LIST | PICKER_IN_LINE,
    PICKER_IN_COMPLETED = 4, // a line with completion
    PICKER_IN_HISTORY = 8,   // a line with a history
};

// clang-format off
static const struct
{
    s32 where;
    PickerCommand command;
    const char *keys, *does;
} picker_keys[] = {
    {PICKER_IN_LIST,      PICKER_ENTER,             "<CR>",                       "choose it"},
    {PICKER_IN_LINE,      PICKER_ENTER,             "<CR>",                       "take the line"},
    {PICKER_IN_ALL,       PICKER_CANCEL,            "<Esc> <C-c> <C-g> <C-[>",    "close"},
    {PICKER_IN_LIST,      PICKER_NEXT,              "<C-n> <C-j> <Down> <Tab>",   "next"},
    {PICKER_IN_LIST,      PICKER_PREVIOUS,          "<C-p> <C-k> <Up> <S-Tab>",   "previous"},
    {PICKER_IN_LIST,      PICKER_FIRST,             "<M-g>",                      "top"},
    {PICKER_IN_LIST,      PICKER_LAST,              "<M-G>",                      "bottom"},
    {PICKER_IN_LIST,      PICKER_PAGE_DOWN,         "<C-d> <PageDown>",           "page down"},
    {PICKER_IN_LIST,      PICKER_PAGE_UP,           "<C-S-u> <PageUp>",           "page up"},
    {PICKER_IN_COMPLETED, PICKER_COMPLETE_NEXT,     "<Tab>",                      "complete, next choice"},
    {PICKER_IN_COMPLETED, PICKER_COMPLETE_PREVIOUS, "<S-Tab>",                    "previous choice"},
    {PICKER_IN_HISTORY | PICKER_IN_COMPLETED, PICKER_CHOICE_NEXT,     "<C-n> <C-j>", "next choice or line"},
    {PICKER_IN_HISTORY | PICKER_IN_COMPLETED, PICKER_CHOICE_PREVIOUS, "<C-p> <C-k>", "previous choice or line"},
    {PICKER_IN_HISTORY,   PICKER_HISTORY_NEXT,      "<Down> <M-n>",               "next line of the history"},
    {PICKER_IN_HISTORY,   PICKER_HISTORY_PREVIOUS,  "<Up> <M-p>",                 "previous line of the history"},
    {PICKER_IN_ALL,       PICKER_DELETE_LINE,       "<C-u>",                      "delete to the start"},
    {PICKER_IN_ALL,       PICKER_DELETE_WORD,       "<C-w>",                      "delete a word"},
    {PICKER_IN_ALL,       PICKER_DELETE_BEFORE,     "<BS> <C-h>",                 "delete a character"},
    {PICKER_IN_ALL,       PICKER_DELETE_AFTER,      "<Del>",                      "delete the next character"},
    {PICKER_IN_ALL,       PICKER_LEFT,              "<C-b> <Left>",               "a character left"},
    {PICKER_IN_ALL,       PICKER_RIGHT,             "<C-f> <Right>",              "a character right"},
    {PICKER_IN_ALL,       PICKER_START,             "<C-a> <Home>",               "start of the text"},
    {PICKER_IN_ALL,       PICKER_END,               "<C-e> <End>",                "end of the text"},
    {PICKER_IN_ALL,       PICKER_HELP,              "<F1>",                       "show or hide the keys"},
};
// clang-format on

static bool picker_key_works(s32 i)
{
    s32 here = !app.pick.input ? PICKER_IN_LIST
                               : PICKER_IN_LINE | (app.pick.complete ? PICKER_IN_COMPLETED : 0) |
                                     (app.pick.history >= 0 ? PICKER_IN_HISTORY : 0);
    return picker_keys[i].where & here;
}

// is k one of these keys ("<C-n> <Down>")?
static bool picker_keys_have(const char *keys, Key k)
{
    k = key_spelling_normalize(k);
    for (const char *at = keys; at && *at;)
    {
        Key key;
        u64 size = strcspn(at, " ");
        if (key_feed_next(at, size, &key) == size && key_eq(key_spelling_normalize(key), k))
        {
            return true;
        }
        at += size, at += *at == ' ';
    }
    return false;
}

// the list's own key that k is, as its options wrote it, else NULL
static const char *picker_own_key(Key k)
{
    for (s32 i = 0; i < PICKER_MAX_KEYS && app.pick.keys[i].key; i++)
    {
        if (picker_keys_have(app.pick.keys[i].key, k))
        {
            return app.pick.keys[i].key;
        }
    }
    return NULL;
}

static PickerCommand picker_command_of(Key k)
{
    for (s32 i = 0; i < (s32)array_count(picker_keys); i++)
    {
        if (picker_key_works(i) && picker_keys_have(picker_keys[i].keys, k))
        {
            return picker_keys[i].command;
        }
    }
    return PICKER_NOTHING;
}

// a list: move the chosen line
static void picker_move(s32 d)
{
    if (!app.pick.match_count)
    {
        return;
    }
    app.pick.sel = MIN(MAX(app.pick.sel + d, 0), app.pick.match_count - 1);
    app.pick.dirty = true;
}

// input: tab puts the next choice in place of the word (again: the one after)
static void picker_cycle(s32 d);

// tab: the choices for the word at the cursor, shown (none chosen); again, the next in place
static void picker_tab(s32 d)
{
    if (!app.pick.complete)
    {
        return;
    }
    if (!app.pick.listed)
    {
        picker_clear_items();
        u64 start =
            app.pick.complete(app.pick.context, picker_query_text(), app.pick.cur); // (once: MIN would call it twice)
        app.pick.word = MIN(start, app.pick.cur);
        picker_filter(picker_current_word());
        app.pick.cycling = false;
        app.pick.dirty = true;
        if (!app.pick.match_count)
        {
            return;
        }
        if (app.pick.match_count == 1)
        { // the only one: it's typed, nothing to choose from
            const char *item = app.pick.items[app.pick.match[0]];
            picker_replace(app.pick.word, app.pick.cur, item, strlen(item));
            picker_clear_items();
            app.pick.match_count = 0;
            picker_tell_changed();
            return;
        }
        app.pick.listed = true;
        app.pick.rows =
            MIN(app.pick.match_count, MAX(app.opt.minibuffer_lines, 1)); // (only as many lines as there are choices)
        return;
    }
    picker_cycle(d);
}

static void picker_cycle(s32 d)
{
    if (!app.pick.match_count)
    {
        return;
    }
    if (!app.pick.cycling)
    {
        app.pick.sel = d > 0 ? 0 : app.pick.match_count - 1;
    }
    else
    {
        app.pick.sel = (app.pick.sel + d + app.pick.match_count) % app.pick.match_count;
    }
    const char *item = app.pick.items[app.pick.match[app.pick.sel]];
    picker_replace(MIN(app.pick.word, app.pick.cur), app.pick.cur, item,
                   strlen(item)); // (the word, or what tab put there)
    app.pick.cycling = true;
    app.pick.dirty = true;
    picker_tell_changed();
}

// input: up/down through earlier lines
// (as Neovim's: what's typed picks the lines that start with it)
static void picker_history_move(s32 d)
{
    if (app.pick.history < 0)
    {
        return;
    }
    s32 n = picker_histories[app.pick.history].n, i = app.pick.hpos;
    if (i >= n)
    {
        i = n;
        buffer_clear(&app.pick.typed);
        buffer_append(&app.pick.typed, app.pick.query.p, app.pick.query.len);
    }
    const char *typed = app.pick.typed.p ? (char *)app.pick.typed.p : "";
    u64 typed_size = app.pick.typed.len;
    do
    {
        i += d;
    } while (i >= 0 && i < n && strncmp(picker_histories[app.pick.history].line[i], typed, typed_size) != 0);
    if (i < 0)
    {
        return;
    }
    if (i > n)
    {
        i = n;
    }
    app.pick.hpos = i;
    app.pick.in_history = true;
    picker_set_text(i == n ? typed : picker_histories[app.pick.history].line[i]);
    app.pick.in_history = false;
}

static void picker_delete_before(void)
{
    if (app.pick.input && !app.pick.query.len)
    {
        picker_finish(-1, NULL, NULL); // (as Neovim's command line)
    }
    else if (app.pick.cur)
    {
        picker_delete_range(picker_previous_char(app.pick.cur), app.pick.cur);
    }
}

static void picker_delete_word(void)
{
    u64 a = app.pick.cur;
    while (a > 0 && app.pick.query.p[a - 1] == ' ')
    {
        a--;
    }
    while (a > 0 && app.pick.query.p[a - 1] != ' ')
    {
        a--;
    }
    picker_delete_range(a, app.pick.cur);
}

static void picker_type(Key k)
{
    if (k.cp < 32 || k.cp >= 0x110000 || k.mods & (MOD_CTRL | MOD_ALT | MOD_SUPER))
    {
        return;
    }
    s32 cp = k.cp;
    if ((k.mods & MOD_SHIFT) && cp >= 'a' && cp <= 'z')
    {
        cp -= 'a' - 'A';
    }
    char u[4];
    picker_text(u, (u64)utf8_encode((u32)cp, u));
}

static void picker_run(PickerCommand command)
{
    s32 page = MAX(app.opt.minibuffer_lines, 1);
    switch (command)
    {
        case PICKER_NOTHING:
            break;
        case PICKER_ENTER:
            picker_finish(app.pick.input ? -1 : picker_chosen(), picker_query_text(), NULL);
            break;
        case PICKER_CANCEL:
            picker_finish(-1, NULL, NULL);
            break;
        case PICKER_NEXT:
            picker_move(1);
            break;
        case PICKER_PREVIOUS:
            picker_move(-1);
            break;
        case PICKER_PAGE_DOWN:
            picker_move(page);
            break;
        case PICKER_PAGE_UP:
            picker_move(-page);
            break;
        case PICKER_FIRST:
            picker_move(-app.pick.match_count);
            break;
        case PICKER_LAST:
            picker_move(app.pick.match_count);
            break;
        case PICKER_COMPLETE_NEXT:
            picker_tab(1);
            break;
        case PICKER_COMPLETE_PREVIOUS:
            picker_tab(-1);
            break;
        case PICKER_CHOICE_NEXT:
            app.pick.listed ? picker_cycle(1) : picker_history_move(1);
            break;
        case PICKER_CHOICE_PREVIOUS:
            app.pick.listed ? picker_cycle(-1) : picker_history_move(-1);
            break;
        case PICKER_HISTORY_NEXT:
            picker_history_move(1);
            break;
        case PICKER_HISTORY_PREVIOUS:
            picker_history_move(-1);
            break;
        case PICKER_DELETE_LINE:
            picker_delete_range(0, app.pick.cur);
            break;
        case PICKER_DELETE_WORD:
            picker_delete_word();
            break;
        case PICKER_DELETE_BEFORE:
            picker_delete_before();
            break;
        case PICKER_DELETE_AFTER:
            picker_delete_range(app.pick.cur, picker_next_char(app.pick.cur));
            break;
        case PICKER_LEFT:
            picker_cursor_to(picker_previous_char(app.pick.cur));
            break;
        case PICKER_RIGHT:
            picker_cursor_to(picker_next_char(app.pick.cur));
            break;
        case PICKER_START:
            picker_cursor_to(0);
            break;
        case PICKER_END:
            picker_cursor_to(app.pick.query.len);
            break;
        case PICKER_HELP:
            app.pick.help = !app.pick.help;
            app.layout_dirty = true; // (what it covered)
            break;
    }
}

static void picker_key(Key k)
{
    if (app.pick.confirm)
    {
        picker_finish(-1, k.cp == 'y' && !(k.mods & ~MOD_SHIFT) ? "y" : NULL, NULL);
        return;
    }
    const char *own = picker_own_key(k);
    PickerCommand command = own ? PICKER_NOTHING : picker_command_of(k);
    if (!own && !command && (k.mods & MOD_SHIFT))
    { // (shift with a key that has no meaning of its own with it: the key)
        Key plain = {k.cp, k.mods & ~MOD_SHIFT};
        own = picker_own_key(plain);
        command = own ? PICKER_NOTHING : picker_command_of(plain);
    }
    if (own && strcmp(own, "<CR>") != 0)
    {
        picker_finish(picker_chosen(), picker_query_text(), own);
    }
    else if (own || command)
    {
        picker_run(own ? PICKER_ENTER : command);
    }
    else
    {
        picker_type(k);
    }
    picker_tell_moved();
}

// ---------------------------------------------------------------------------
// drawing

// text at x clipped to max columns, the bytes listed in pos (sorted) in color hl
static s32 picker_put_line(Screen *s, s32 x, s32 y, s32 max, const char *str, u32 fg, u32 bg, u16 attrs, const s32 *pos,
                           u32 hl)
{
    s32 used = 0, k = 0;
    for (const char *p = str; *p && used < max;)
    {
        s32 n = utf8_len((u8)*p);
        if ((s32)strnlen(p, (u64)n) < n)
        {
            break;
        }
        s32 off = (s32)(p - str);
        bool m = false;
        while (pos && pos[k] >= 0 && pos[k] < off)
        {
            k++;
        }
        if (pos && pos[k] == off)
        {
            m = true;
        }
        char g[24] = {0}; // (the character and the combining marks after it: one cell, or two if it is wide)
        u64 size = (u64)n;
        memcpy(g, p, size);
        p += n;
        for (s32 next = utf8_len((u8)*p);
             *p && (s32)strnlen(p, (u64)next) == next && screen_char_columns(p) == 0 && size + (u64)next < sizeof g;
             next = utf8_len((u8)*p))
        {
            memcpy(g + size, p, (u64)next);
            size += (u64)next, p += next;
        }
        s32 drawn = screen_text(s, x + used, y, max - used, g, m ? hl : fg, bg,
                                m ? (u16)(attrs | GHOSTTY_STYLE_FLAG_BOLD) : attrs);
        if (!drawn)
        {
            break; // (a wide character with one column left)
        }
        used += drawn;
    }
    return used;
}

// the minibuffer's height: it doesn't jump as you type
static s32 picker_height(void)
{
    s32 rows = app.pick.confirm ? 0 : app.pick.rows;
    return MIN(1 + rows, MAX(app.scr.rows - (app.opt.bar == 1 ? 1 : 0), 1));
}

static s32 picker_top(void)
{
    return app.pick.on ? app.scr.rows - picker_height() : app.scr.rows;
}

// As fzf-lua's: the list's own keys and then the minibuffer's, in columns, over the whole width; typing goes on below
static void picker_help_draw(void)
{
    if (!app.pick.on || !app.pick.help || app.pick.confirm)
    {
        return;
    }
    char keys[PICKER_MAX_KEYS + array_count(picker_keys)][64];
    const char *does[array_count(keys)];
    s32 count = 0, key_width = 0, does_width = 0;
    for (; count < PICKER_MAX_KEYS && app.pick.keys[count].key; count++)
    {
        copy_text(keys[count], sizeof keys[0], app.pick.keys[count].key);
        does[count] = app.pick.keys[count].does;
    }
    for (s32 i = 0; i < (s32)array_count(picker_keys); i++)
    {
        u64 used = 0;
        keys[count][0] = 0;
        for (const char *at = picker_keys[i].keys; *at && picker_key_works(i);)
        { // (without those the list has for something else)
            Key key;
            char word[24];
            u64 size = strcspn(at, " ");
            snprintf(word, sizeof word, "%.*s", (s32)size, at);
            if (key_feed_next(word, size, &key) && !picker_own_key(key))
            {
                text_append(keys[count], sizeof keys[0], &used, used ? " " : "", word);
            }
            at += size, at += *at == ' ';
        }
        does[count] = picker_keys[i].does;
        count += used > 0;
    }
    for (s32 i = 0; i < count; i++)
    {
        key_width = MAX(key_width, screen_text_columns(keys[i]));
        does_width = MAX(does_width, screen_text_columns(does[i]));
    }
    Screen *s = &app.scr;
    const Options *o = &app.opt;
    s32 column = key_width + 2 + does_width + 3, columns = MAX((s->cols - 1) / column, 1);
    s32 space = picker_top() - (app.opt.bar == 1 ? 1 : 0) - 1; // (less the line above it)
    s32 rows = MIN((count + columns - 1) / columns, space);
    if (rows < 1)
    {
        return;
    }
    s32 y0 = picker_top() - rows - 1;
    screen_fill(s, 0, y0, s->cols, rows + 1, COLOR_DEFAULT, o->c_bar_bg);
    for (s32 x = 0; x < s->cols; x++)
    {
        screen_put(s, x, y0, "─", o->c_border_active, o->c_bar_bg);
    }
    if (app.overlay_count < (s32)array_count(app.overlays))
    { // (images aren't drawn there)
        app.overlays[app.overlay_count++] = (OverlayBox){0, y0, s->cols, rows + 1};
    }
    for (s32 i = 0; i < MIN(count, rows * columns); i++)
    {
        s32 x = 1 + i / rows * column, y = y0 + 1 + i % rows;
        screen_text(s, x, y, MIN(key_width, s->cols - x), keys[i], COLOR_DEFAULT, o->c_bar_bg, GHOSTTY_STYLE_FLAG_BOLD);
        x += key_width + 2; // (what it does: in the theme's cyan)
        screen_text(s, x, y, MAX(MIN(does_width, s->cols - x), 0), does[i], COLOR_PALETTE(6), o->c_bar_bg, 0);
    }
}

static void picker_draw(void)
{
    Screen *s = &app.scr;
    const Options *o = &app.opt;
    s32 h = picker_height(), y0 = s->rows - h;
    s32 titles = app.pick.titles && h > (app.pick.header ? 3 : 2) ? 1 : 0; // (a very low screen: the choices first)
    s32 header = titles + (app.pick.header && h > 1 ? 1 : 0), list = h - 1 - header;
    if (app.pick.sel >= 0 && app.pick.sel < app.pick.top)
    {
        app.pick.top = app.pick.sel;
    }
    if (app.pick.sel >= app.pick.top + list)
    {
        app.pick.top = app.pick.sel - list + 1;
    }
    screen_fill(s, 0, y0, s->cols, h, COLOR_DEFAULT, o->c_bar_bg);
    // the prompt line: the prompt, what's typed, and how many match
    s32 x = 1;
    x += screen_text(s, x, y0, s->cols - x, app.pick.prompt, o->c_match, o->c_bar_bg, GHOSTTY_STYLE_FLAG_BOLD);
    s32 qx = x;
    x += screen_text(s, x, y0, s->cols - x, picker_query_text(), COLOR_DEFAULT, o->c_bar_bg, 0);
    s32 right = s->cols;
    if (!app.pick.input || app.pick.match_count)
    {
        char count[48];
        if (app.pick.input && app.pick.sel >= 0)
        {
            snprintf(count, sizeof count, "%d/%d ", app.pick.sel + 1, app.pick.match_count);
        }
        else if (app.pick.input)
        {
            snprintf(count, sizeof count, "%d ", app.pick.match_count);
        }
        else
        {
            snprintf(count, sizeof count, "%d/%d ", app.pick.match_count, app.pick.item_count);
        }
        s32 cw = screen_text_columns(count);
        right = s->cols - cw;
        screen_text(s, right, y0, cw, count, o->c_bar_fg, o->c_bar_bg, 0);
    }
    char hint[240];
    snprintf(hint, sizeof hint, "%s%s<F1> keys", app.pick.note, app.pick.note[0] ? "  " : "");
    s32 hw = app.pick.confirm ? 0 : screen_text_columns(hint);
    if (hw && right - hw - 2 > x + 2)
    {
        screen_text(s, right - hw - 2, y0, hw, hint, o->c_bar_fg, o->c_bar_bg, 0);
    }
    // the cursor
    s32 cc = qx;
    for (u64 i = 0; i < app.pick.cur && app.pick.query.p;)
    {
        s32 n = utf8_len(app.pick.query.p[i]);
        if (i + (u64)n > app.pick.query.len)
        {
            break;
        }
        cc += screen_char_columns((const char *)app.pick.query.p + i);
        i += (u64)n;
    }
    app.cursor_x = MIN(cc, s->cols - 1), app.cursor_y = y0;
    app.cursor_block = false;
    if (titles)
    {
        screen_text(s, 2, y0 + 1, s->cols - 3, app.pick.titles, o->c_match, o->c_bar_bg, 0);
    }
    if (header > titles)
    {
        screen_text(s, 2, y0 + 1 + titles, s->cols - 3, app.pick.header, o->c_bar_fg, o->c_bar_bg, 0);
    }
    // the choices, best first
    const char *q = app.pick.input ? (app.pick.cycling ? "" : picker_current_word()) : picker_query_text();
    s32 pos[256];
    s32 dcol = 0; // where descriptions start: after the widest choice shown
    for (s32 r = 0; r < list && app.pick.top + r < app.pick.match_count; r++)
    {
        if (app.pick.descs[app.pick.match[app.pick.top + r]])
        {
            dcol = MAX(dcol, screen_text_columns(app.pick.items[app.pick.match[app.pick.top + r]]));
        }
    }
    dcol = MIN(dcol + 3, s->cols / 2);
    for (s32 r = 0; r < list; r++)
    {
        s32 i = app.pick.top + r, y = y0 + 1 + header + r;
        if (i >= app.pick.match_count)
        {
            break;
        }
        bool sel = i == app.pick.sel;
        u32 bg = sel ? o->c_select : o->c_bar_bg;
        if (sel)
        {
            screen_fill(s, 0, y, s->cols, 1, COLOR_DEFAULT, bg);
        }
        s32 idx = app.pick.match[i];
        const char *item = app.pick.items[idx];
        bool hl = *q && fuzzy_score(item, q, pos, (s32)array_count(pos)) >= 0;
        if (sel)
        {
            screen_text(s, 0, y, 1, "❯", o->c_match, bg, GHOSTTY_STYLE_FLAG_BOLD);
        }
        picker_put_line(s, 2, y, s->cols - 3, item, sel ? COLOR_DEFAULT : o->c_tab_fg, bg,
                        sel ? GHOSTTY_STYLE_FLAG_BOLD : 0, hl ? pos : NULL, o->c_match);
        const char *d = app.pick.descs[idx];
        if (d && 2 + dcol < s->cols - 1)
        {
            s32 desc_x = 2 + dcol;
            u64 badge_length = strlen(app.pick.badge);
            if (badge_length && !strncmp(d, app.pick.badge, badge_length))
            {
                desc_x += screen_text(s, desc_x, y, s->cols - 1 - desc_x, app.pick.badge, o->c_ok, bg,
                                      GHOSTTY_STYLE_FLAG_BOLD);
                d += badge_length;
            }
            if (desc_x < s->cols - 1)
            {
                screen_text(s, desc_x, y, s->cols - 1 - desc_x, d, o->c_bar_fg, bg, 0);
            }
        }
    }
    if (!app.pick.match_count && list > 0 && !app.pick.input)
    {
        screen_text(s, 2, y0 + 1 + header, s->cols - 3, app.pick.item_count ? "no match" : "nothing to choose",
                    o->c_bar_fg, o->c_bar_bg, 0);
    }
    app.pick.dirty = false;
}
