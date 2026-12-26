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

// a list as it is being used, to go on in it when it is made again
typedef struct
{
    char command[32]; // PickerOptions.refresh
    char *query, *chosen;
    u64 query_size;
    s32 line; // the chosen one's, if it is gone
    bool help;
    char **ids; // the rows with flags
    u8 *flags;
    s32 flagged_count;
    char question[sizeof app.pick.question];
    const char *question_key;
} PickerPlace;

// the list left for another minibuffer (PickerOptions.returns)
static struct
{
    Arena *arena; // until the next one is left, or the program ends
    PickerPlace place;
} picker_left;

static void picker_history_note(const char *name, const char *line)
{
    picker_history_add(picker_history_find(name, true), line);
}

static const char *picker_history_last(const char *name)
{
    s32 h = picker_history_find(name, true);
    return h >= 0 && picker_histories[h].n ? picker_histories[h].line[picker_histories[h].n - 1] : NULL;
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
    arena_release(picker_left.arena);
    picker_left.arena = NULL;
}

// ---------------------------------------------------------------------------
// the choices

enum
{ // a row's (Picker.flags)
    PICKER_MARKED = 1,
    PICKER_ASKED = 2, // the question open is about it
};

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
    app.pick.ids = NULL;
    app.pick.flags = NULL;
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
        row->p[i] = row->p[i] == '\t' || row->p[i] == '\n' ? ' ' : row->p[i]; // (a tab ends the cell)
    }
    buffer_append_byte(row, '\t');
}

// a list's rows, of cells, padded in place (into the arena), and the titles as the rows are (PickerOptions.titles)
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
    return shown_titles;
}

static void picker_start(const char *const *items, s32 n, const PickerOptions *o, PickDone done, const void *context,
                         u64 context_size);

static s32 picker_open(const char *const *items, s32 n, const PickerOptions *o, PickDone done, const void *context,
                       u64 context_size)
{
    if (context_size > PICKER_CONTEXT_SIZE)
    {
        LOG("picker: context too large (%" PRIu64 " bytes)", context_size);
        arena_release(o ? o->arena : NULL);
        return -1;
    }
    if (!app.pick.on)
    {
        picker_start(items, n, o, done, context, context_size);
        return 0;
    }
    // Closing the open picker runs its callback, which may free the list items points
    // into (a picker opened again while it's open): take a copy first.
    ArenaTemp scratch = scratch_begin(NULL);
    char **copy = arena_push_array(scratch.arena, char *, MAX(n, 1));
    for (s32 i = 0; i < n; i++)
    {
        copy[i] = arena_copy_text(scratch.arena, items[i]);
    }
    u8 context_copy[PICKER_CONTEXT_SIZE];
    if (context_size)
    {
        memcpy(context_copy, context, context_size);
    }
    picker_close();
    picker_start((const char *const *)copy, n, o, done, context_copy, context_size);
    scratch_end(scratch);
    return 0;
}

static void picker_start(const char *const *items, s32 n, const PickerOptions *o, PickDone done, const void *context,
                         u64 context_size)
{
    picker_close();
    app.pick.on = true;
    snprintf(app.pick.prompt, sizeof app.pick.prompt, "%s", o && o->prompt ? o->prompt : "> ");
    snprintf(app.pick.note, sizeof app.pick.note, "%s", o && o->note ? o->note : "");
    snprintf(app.pick.refresh, sizeof app.pick.refresh, "%s", o && o->refresh ? o->refresh : "");
    app.pick.keep_order = o && o->keep_order;
    for (s32 i = 0; o && i < PICKER_MAX_KEYS; i++)
    {
        app.pick.keys[i] = o->keys[i];
    }
    app.pick.many = o ? o->many : NULL;
    app.pick.stays = o ? o->stays : NULL;
    app.pick.returns = o ? o->returns : NULL;
    app.pick.act = o ? o->act : NULL;
    app.pick.asks = o ? o->asks : NULL;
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
    ArenaTemp scratch = scratch_begin(app.pick.items_arena);
    const char **rows = arena_push_array(scratch.arena, const char *, n + 1), *titles = o ? o->titles : NULL;
    for (s32 i = 0; i < n; i++)
    {
        rows[i] = items[i] ? items[i] : "";
    }
    rows[n] = o ? o->header : NULL; // (in the same columns)
    if (titles)
    {
        titles = picker_align(scratch.arena, rows, n + (rows[n] != NULL), titles);
    }
    for (s32 i = 0; i < n; i++)
    {
        picker_item_add(rows[i], NULL);
    }
    app.pick.ids = arena_push_array(app.pick.items_arena, char *, n + 1);
    app.pick.flags = arena_push_array(app.pick.items_arena, u8, n + 1);
    for (s32 i = 0; i < n; i++)
    {
        app.pick.ids[i] = o && o->ids ? arena_copy_text(app.pick.items_arena, o->ids[i]) : app.pick.items[i];
        app.pick.flags[i] = o && o->marked && o->marked[i] ? PICKER_MARKED : 0;
    }
    app.pick.header = rows[n] ? picker_one_line(rows[n]) : NULL;
    app.pick.titles = titles ? picker_one_line(titles) : NULL;
    scratch_end(scratch);
    app.pick.rows = app.pick.input ? 0 : MIN(app.pick.item_count, MAX(app.opt.minibuffer_lines, 1));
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

static PickerPlace picker_place(Arena *arena)
{
    s32 item = picker_chosen();
    PickerPlace place = {.query = arena_push_text(arena, picker_query_text(), app.pick.query.len),
                         .query_size = app.pick.query.len,
                         .chosen = item >= 0 ? arena_copy_text(arena, app.pick.ids[item]) : NULL,
                         .line = app.pick.sel,
                         .help = app.pick.help,
                         .ids = arena_push_array(arena, char *, app.pick.item_count + 1),
                         .flags = arena_push_array(arena, u8, app.pick.item_count + 1),
                         .question_key = app.pick.question_key};
    copy_text(place.command, sizeof place.command, app.pick.refresh);
    copy_text(place.question, sizeof place.question, app.pick.question);
    for (s32 i = 0; i < app.pick.item_count; i++)
    {
        if (app.pick.flags[i])
        {
            place.flags[place.flagged_count] = app.pick.flags[i];
            place.ids[place.flagged_count++] = arena_copy_text(arena, app.pick.ids[i]);
        }
    }
    return place;
}

// the list made again, with what was typed, the row chosen and the marks, wherever they are now
static void picker_place_show(const PickerPlace *place)
{
    clear_error();
    if (command_run(place->command))
    {
        LOG("%s: %s", place->command, error_message());
        clear_error();
        return;
    }
    if (!app.pick.on || strcmp(app.pick.refresh, place->command) != 0)
    {
        return;
    }
    picker_text(place->query, place->query_size);
    app.pick.sel = MAX(0, MIN(place->line, app.pick.match_count - 1));
    for (s32 i = 0; place->chosen && i < app.pick.match_count; i++)
    {
        if (!strcmp(app.pick.ids[app.pick.match[i]], place->chosen))
        {
            app.pick.sel = i;
            break;
        }
    }
    bool asked = false; // (about rows that are still there)
    for (s32 i = 0; i < app.pick.item_count && place->flagged_count; i++)
    {
        for (s32 j = 0; j < place->flagged_count; j++)
        {
            if (!strcmp(app.pick.ids[i], place->ids[j]))
            {
                app.pick.flags[i] = place->flags[j];
                asked = asked || (place->flags[j] & PICKER_ASKED);
                break;
            }
        }
    }
    if (asked)
    {
        copy_text(app.pick.question, sizeof app.pick.question, place->question);
        app.pick.question_key = place->question_key;
    }
    app.pick.help = place->help;
}

// (once a tick, however many events said so: a list can ask the server, and wait for it)
static void picker_refresh_tick(void)
{
    if (!app.pick.on || !app.pick.refresh_due)
    {
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    PickerPlace place = picker_place(scratch.arena);
    picker_close(); // (first: its callback frees what the list it made points to)
    picker_place_show(&place);
    scratch_end(scratch);
}

// a key of PickerOptions.returns: `done` opens another minibuffer, and the list comes back when that one ends
static void picker_leave(const char *key)
{
    if (picker_chosen() < 0)
    {
        return;
    }
    arena_release(picker_left.arena);
    picker_left.arena = arena_create(4096);
    picker_left.place = picker_place(picker_left.arena);
    picker_finish(picker_chosen(), picker_query_text(), key);
    app.pick.comes_back = app.pick.on;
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
    if (!app.pick.on || app.pick.confirm || app.pick.question[0])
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
    PICKER_MARK_NEXT,
    PICKER_MARK_PREVIOUS,
    PICKER_MARK_ALL,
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
    PICKER_IN_MARKED = 16,   // a list whose rows can be marked (PickerOptions.many)
    PICKER_IN_UNMARKED = 32, // any other list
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
    {PICKER_IN_MARKED,    PICKER_MARK_NEXT,         "<Tab>",                      "mark it, next"},
    {PICKER_IN_MARKED,    PICKER_MARK_PREVIOUS,     "<S-Tab>",                    "mark it, previous"},
    {PICKER_IN_MARKED,    PICKER_MARK_ALL,          "<M-a>",                      "mark all, or none"},
    {PICKER_IN_MARKED,    PICKER_NEXT,              "<C-n> <C-j> <Down>",         "next"},
    {PICKER_IN_MARKED,    PICKER_PREVIOUS,          "<C-p> <C-k> <Up>",           "previous"},
    {PICKER_IN_UNMARKED,  PICKER_NEXT,              "<C-n> <C-j> <Down> <Tab>",   "next"},
    {PICKER_IN_UNMARKED,  PICKER_PREVIOUS,          "<C-p> <C-k> <Up> <S-Tab>",   "previous"},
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
    s32 here = !app.pick.input ? PICKER_IN_LIST | (app.pick.many ? PICKER_IN_MARKED : PICKER_IN_UNMARKED)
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

// a list: the chosen line marked, or not, and on to the next
static void picker_mark(s32 d)
{
    s32 item = picker_chosen();
    if (item >= 0)
    {
        app.pick.flags[item] ^= PICKER_MARKED;
        picker_move(d);
    }
}

// every line that matches marked; if they are, none
static void picker_mark_all(void)
{
    bool all = true;
    for (s32 i = 0; i < app.pick.match_count; i++)
    {
        all = all && (app.pick.flags[app.pick.match[i]] & PICKER_MARKED);
    }
    for (s32 i = 0; i < app.pick.match_count; i++)
    {
        app.pick.flags[app.pick.match[i]] = all ? 0 : PICKER_MARKED;
    }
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
        case PICKER_MARK_NEXT:
            picker_mark(1);
            break;
        case PICKER_MARK_PREVIOUS:
            picker_mark(-1);
            break;
        case PICKER_MARK_ALL:
            picker_mark_all();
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

// how many rows have a flag
static s32 picker_flagged(u8 flag)
{
    s32 count = 0;
    for (s32 i = 0; app.pick.flags && i < app.pick.item_count; i++)
    {
        count += (app.pick.flags[i] & flag) != 0;
    }
    return count;
}

static void picker_flags_clear(u8 flag)
{
    for (s32 i = 0; app.pick.flags && i < app.pick.item_count; i++)
    {
        app.pick.flags[i] &= (u8)~flag;
    }
}

// is a key one of these ("<C-x> <CR>")?
static bool picker_key_is_of(const char *keys, const char *key)
{
    return keys && strstr(keys, key) != NULL;
}

static bool picker_acts(const char *key)
{
    return app.pick.act && (picker_key_is_of(app.pick.many, key) || picker_key_is_of(app.pick.stays, key));
}

// The rows a key acts on, in the list's order: those asked about, else the marked ones (those hidden by what is typed
// too), else the one chosen.
static PickerRows picker_rows(Arena *arena, const char *key, bool asked)
{
    PickerRows rows = {.key = key, .query = arena_copy_text(arena, picker_query_text())};
    const char **ids = arena_push_array(arena, const char *, app.pick.item_count + 1);
    s32 *indexes = arena_push_array(arena, s32, app.pick.item_count + 1), chosen = picker_chosen();
    u8 flag = asked                                                                   ? PICKER_ASKED
              : picker_key_is_of(app.pick.many, key) && picker_flagged(PICKER_MARKED) ? PICKER_MARKED
                                                                                      : 0;
    for (s32 i = 0; i < app.pick.item_count; i++)
    {
        if (flag ? app.pick.flags[i] & flag : i == chosen)
        {
            rows.current = i == chosen ? rows.count : rows.current;
            ids[rows.count] = arena_copy_text(arena, app.pick.ids[i]);
            indexes[rows.count++] = i;
        }
    }
    rows.ids = ids, rows.indexes = indexes;
    return rows;
}

// a key that is PickerOptions.act's
static void picker_act(const char *key, bool asked)
{
    bool stays = picker_key_is_of(app.pick.stays, key);
    ArenaTemp scratch = scratch_begin(NULL);
    PickerRows rows = picker_rows(scratch.arena, key, asked);
    picker_flags_clear(PICKER_ASKED);
    if (!rows.count)
    {
        if (!stays)
        {
            picker_finish(-1, rows.query, !strcmp(key, "<CR>") ? NULL : key);
        }
        scratch_end(scratch);
        return;
    }
    if (!asked && app.pick.asks && app.pick.asks(app.pick.context, &rows, app.pick.question, sizeof app.pick.question))
    {
        for (s32 i = 0; i < rows.count; i++)
        {
            app.pick.flags[rows.indexes[i]] |= PICKER_ASKED;
        }
        app.pick.question_key = key;
        app.pick.dirty = true;
        scratch_end(scratch);
        return;
    }
    PickerAct act = app.pick.act;
    Arena *owned = NULL;
    _Alignas(16) u8 context[PICKER_CONTEXT_SIZE]; // (a copy: act may close the minibuffer, or open another)
    memcpy(context, app.pick.context, app.pick.context_size);
    if (stays)
    {
        picker_flags_clear(PICKER_MARKED);
        app.pick.refresh_due = app.pick.refresh[0] != 0;
        app.pick.dirty = true;
    }
    else
    {
        owned = app.pick.owned;
        app.pick.owned = NULL, app.pick.done = NULL;
        picker_close();
    }
    clear_error();
    act(context, &rows);
    arena_release(owned);
    scratch_end(scratch);
}

static void picker_names(char *out, u64 size, const char *const *names, s32 count)
{
    u64 used = 0;
    s32 named = count > 4 ? 3 : count;
    out[0] = 0;
    for (s32 i = 0; i < named; i++)
    {
        char name[64];
        copy_text(name, sizeof name, names[i]);
        text_append(out, size, &used, !i ? "" : i == count - 1 ? " and " : ", ", name);
    }
    if (named < count)
    {
        char more[32];
        snprintf(more, sizeof more, "%d more", count - named);
        text_append(out, size, &used, " and ", more);
    }
}

static void picker_each(const PickerRows *rows, s32 (*each)(const char *id), const char *did, const char *noun)
{
    char error[512] = "";
    s32 failed = 0;
    for (s32 i = 0; i < rows->count; i++)
    {
        clear_error();
        if (each(rows->ids[i]) && !failed++)
        {
            take_error(error, sizeof error);
        }
    }
    clear_error();
    if (failed && rows->count == 1)
    {
        notify(true, "%s", error);
    }
    else if (failed)
    {
        notify(true, "%d of %d %ss not %s: %s", failed, rows->count, noun, did, error);
    }
    else if (rows->count == 1)
    {
        notify(false, "%s the %s", did, noun);
    }
    else
    {
        notify(false, "%s %d %ss", did, rows->count, noun);
    }
}

static void picker_key_in(Key k)
{
    if (app.pick.question[0])
    {
        app.pick.question[0] = 0;
        app.pick.dirty = true;
        if (k.cp == 'y' && !(k.mods & ~MOD_SHIFT))
        {
            picker_act(app.pick.question_key, true);
        }
        else
        {
            picker_flags_clear(PICKER_ASKED);
        }
        return;
    }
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
    const char *acting = own ? own : command == PICKER_ENTER ? "<CR>" : NULL;
    if (acting && picker_acts(acting))
    {
        picker_act(acting, false);
    }
    else if (own && picker_key_is_of(app.pick.returns, own))
    {
        picker_leave(own);
    }
    else if (own && strcmp(own, "<CR>") != 0)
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

static void picker_key(Key k)
{
    bool comes_back = app.pick.comes_back;
    picker_key_in(k);
    if (comes_back && !app.pick.on)
    {
        picker_place_show(&picker_left.place);
    }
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
    char keys[PICKER_MAX_KEYS + array_count(picker_keys)][64], does[array_count(keys)][80];
    s32 count = 0, key_width = 0, does_width = 0;
    for (; count < PICKER_MAX_KEYS && app.pick.keys[count].key; count++)
    {
        copy_text(keys[count], sizeof keys[0], app.pick.keys[count].key);
        snprintf(does[count], sizeof does[0], "%s%s", app.pick.keys[count].does,
                 picker_key_is_of(app.pick.many, keys[count]) ? " (or the marked)" : "");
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
        copy_text(does[count], sizeof does[0], picker_keys[i].does);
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
    s32 text_x = app.pick.many ? 3 : 2;                                // (after the chosen line's ❯, and the marks)
    bool room = h > (app.pick.header ? 3 : 2) || !app.pick.item_count; // (a very low screen: the choices first)
    s32 titles = app.pick.titles && room ? 1 : 0;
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
    // the prompt line: the prompt, what's typed, and how many match; or a question about the list, its end always there
    bool asks = app.pick.question[0] != 0;
    s32 x = 1;
    x += screen_text(s, x, y0, MAX(s->cols - x - (asks ? 8 : 0), 0), asks ? app.pick.question : app.pick.prompt,
                     o->c_match, o->c_bar_bg, GHOSTTY_STYLE_FLAG_BOLD);
    s32 qx = x;
    x += screen_text(s, x, y0, s->cols - x, asks ? " (y/n) " : picker_query_text(), asks ? o->c_match : COLOR_DEFAULT,
                     o->c_bar_bg, asks ? GHOSTTY_STYLE_FLAG_BOLD : 0);
    qx = asks ? x : qx;
    s32 right = s->cols + 1; // (no count: the hint ends where the count would)
    if (!asks && (!app.pick.input || app.pick.match_count))
    {
        char count[64];
        s32 marked = picker_flagged(PICKER_MARKED);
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
            u64 used = 0;
            char number[24] = "";
            snprintf(number, sizeof number, "%d marked  ", marked);
            text_append(count, sizeof count, &used, "", marked ? number : "");
            snprintf(number, sizeof number, "%d/%d ", app.pick.match_count, app.pick.item_count);
            text_append(count, sizeof count, &used, "", number);
        }
        s32 cw = screen_text_columns(count);
        right = s->cols - cw;
        screen_text(s, right, y0, cw, count, o->c_bar_fg, o->c_bar_bg, 0);
    }
    char hint[240];
    snprintf(hint, sizeof hint, "%s%s<F1> keys", app.pick.note, app.pick.note[0] ? "  " : "");
    s32 hw = app.pick.confirm || asks ? 0 : screen_text_columns(hint);
    if (hw && right - hw - 2 > x + 2)
    {
        screen_text(s, right - hw - 2, y0, hw, hint, o->c_bar_fg, o->c_bar_bg, 0);
    }
    // the cursor
    s32 cc = qx;
    for (u64 i = 0; !asks && i < app.pick.cur && app.pick.query.p;)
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
        screen_text(s, text_x, y0 + 1, s->cols - text_x - 1, app.pick.titles, o->c_match, o->c_bar_bg, 0);
    }
    if (header > titles)
    {
        screen_text(s, text_x, y0 + 1 + titles, s->cols - text_x - 1, app.pick.header, o->c_bar_fg, o->c_bar_bg, 0);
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
        if (app.pick.flags && idx < app.pick.item_count && (app.pick.flags[idx] & PICKER_MARKED))
        {
            screen_text(s, 1, y, 1, "●", o->c_match, bg, 0);
        }
        picker_put_line(s, text_x, y, s->cols - text_x - 1, item, sel ? COLOR_DEFAULT : o->c_tab_fg, bg,
                        sel ? GHOSTTY_STYLE_FLAG_BOLD : 0, hl ? pos : NULL, o->c_match);
        const char *d = app.pick.descs[idx];
        if (d && 2 + dcol < s->cols - 1)
        {
            screen_text(s, 2 + dcol, y, s->cols - 3 - dcol, d, o->c_bar_fg, bg, 0);
        }
    }
    if (!app.pick.match_count && list > 0 && !app.pick.input)
    {
        screen_text(s, text_x, y0 + 1 + header, s->cols - text_x - 1,
                    app.pick.item_count ? "no match" : "nothing to choose", o->c_bar_fg, o->c_bar_bg, 0);
    }
    app.pick.dirty = false;
}
