// Marks and the jump list, as Neovim's. m{a-z} marks a place in a pane's text, m{A-Z} one in any pane of any session;
// ' and ` go back to it. A jump (G, a search, a mark, going to another pane) leaves its place on the jump list, and
// <C-o> and <C-i> go back and forward along it, across panes and sessions.
//
// A place is a cell of a pane's text. While its pane is here a tracked reference of libghostty keeps it on its text
// (output that scrolls the oldest away, a new width); when the pane goes (closed, its session left, rextty ended) it
// keeps the start of its line's text and how far it was from the end, and finds its line again by them when it is
// used. The marks a-z and A-Z are written to the data folder, as Neovim's shada, for the next start.

static struct
{
    Arena *arena; // the marks array: until rextty ends (mark_free)
    Mark *marks;  // every pane's own and the global ones
    s32 mark_count, mark_capacity;
    MarkPlace context; // ' and `: where the last jump came from
    MarkPlace jumps[JUMP_MAX];
    s32 jump_count, jump_index; // jump_index: the place shown (jump_count: the newest, not stored yet)
    bool moving;                // going to a place: focus leaving a pane isn't a jump of its own
    bool file_was_read;
    // a jump waiting for its pane
    struct
    {
        bool on, resolved, first_char;
        MarkPlace place;
        Point at; // (resolved: the place was tracked when the jump began)
        f64 since;
        s32 rows;       // the pane's rows when last looked at
        f64 rows_since; // since when they have been that many (its text has come when they stop growing)
    } pending;
} mark_state;

enum
{
    JUMP_WAIT_MS = 5000, // (a jump to a pane that doesn't come is given up)
    JUMP_TEXT_MS = 2000, // (a line not found in this long: the row it was at)
    JUMP_STILL_MS = 200, // (a pane's text has come when its rows haven't grown in this long)
    MARK_ROWS_MAX =
        5000, // (a line that moved is looked for this far on each side: a whole long history takes too long)
    MARK_COUNT_MAX = 2000, // (then the oldest of a buffer that isn't here goes)
    MARK_SAVED_MAX = 500,  // (a-z in the file, all buffers together: the newest)
};

// the order :marks lists them in, as Neovim's
static const char mark_order[] = "'abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ\"[]<>";

static bool mark_is_global(u32 name)
{
    return name >= 'A' && name <= 'Z';
}

// a pane's own: a-z, and those NORMAL mode sets (the last place in the pane, the last yank, the last selection)
static bool mark_is_local(u32 name)
{
    return (name >= 'a' && name <= 'z') || name == '"' || name == '[' || name == ']' || name == '<' || name == '>';
}

// the ones kept for the next start
static bool mark_is_saved(u32 name)
{
    return mark_is_global(name) || (name >= 'a' && name <= 'z');
}

// ---------------------------------------------------------------------------
// places

// the rows of a terminal's text, scrollback included
static s32 mark_rows(GhosttyTerminal term)
{
    GhosttyTerminalScrollbar bar = {0};
    ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar);
    return (s32)MAX(bar.total, 1);
}

// the start of row y's text, without the spaces at its end
static void mark_row_text(GhosttyTerminal term, s32 y, char *out, u64 size)
{
    u64 used = 0;
    GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_SCREEN, .value = {.coordinate = {.x = 0, .y = (u32)y}}};
    GhosttyGridRef ref = {0};
    u16 cols = 0;
    ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLS, &cols);
    if (ghostty_terminal_grid_ref(term, point, &ref) == GHOSTTY_SUCCESS)
    {
        for (s32 x = 0; x < cols && used + 5 < size; x++)
        {
            ref.x = (u16)x; // (the same row: one lookup for all of it)
            GhosttyCell cell;
            u32 codepoint = 0;
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            if (ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
            {
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &codepoint);
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
            }
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL)
            {
                continue;
            }
            used += (u64)utf8_encode(codepoint >= ' ' ? codepoint : ' ', out + used);
        }
    }
    while (used && out[used - 1] == ' ')
    {
        used--;
    }
    out[used] = 0;
}

static GhosttyTrackedGridRef mark_track(GhosttyTerminal term, Point at)
{
    GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_SCREEN, .value = {.coordinate = {.x = (u16)at.x, .y = (u32)at.y}}};
    GhosttyTrackedGridRef ref = NULL;
    ghostty_terminal_grid_ref_track(term, point, &ref);
    return ref; // (NULL: not there)
}

// what a place keeps when its pane is not here, from a cell of the pane's text
static void mark_place_keep(MarkPlace *place, GhosttyTerminal term, Point at)
{
    place->x = at.x;
    place->rows_from_end = MAX(mark_rows(term) - 1 - at.y, 0);
    mark_row_text(term, at.y, place->line, sizeof place->line);
}

// a row of the text in one window of a buffer, as another counts it (its history can be shorter)
static s32 mark_row_in(const Pane *from, const Pane *to, s32 y)
{
    return from == to ? y : MAX(y - mark_rows(from->term) + mark_rows(to->term), 0);
}

static MarkPlace mark_place_make(const Pane *pane, bool has_point, Point at)
{
    MarkPlace place = {.has_point = has_point};
    copy_text(place.session_id, sizeof place.session_id, app.session_id);
    copy_text(place.block_id, sizeof place.block_id, pane->buffer_id);
    if (has_point && pane->term)
    {
        const Pane *own = pane_by_id(pane->buffer_id); // (the buffer's own window tracks it: it stays the longest)
        if (own && own->term)
        {
            place.ref = mark_track(own->term, (Point){at.x, mark_row_in(pane, own, at.y)});
        }
        if (!place.ref)
        {
            mark_place_keep(&place, pane->term, at);
        }
    }
    return place;
}

static void mark_place_free(MarkPlace *place)
{
    ghostty_tracked_grid_ref_free(place->ref); // (NULL: nothing)
    place->ref = NULL;
}

// where a tracked place is now (false: not tracked, or its text went)
static bool mark_place_tracked(const MarkPlace *place, Point *at)
{
    GhosttyPointCoordinate point;
    if (!place->ref || ghostty_tracked_grid_ref_point(place->ref, GHOSTTY_POINT_TAG_SCREEN, &point) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    *at = (Point){point.x, (s32)point.y};
    return true;
}

// a place's pane: of the session shown, or of the one kept, whose terminals hold its places too
static Pane *mark_pane(const MarkPlace *place)
{
    bool kept = app.kept_session_id[0] && !strcmp(place->session_id, app.kept_session_id);
    for (s32 i = 0; kept && i < app.kept_count; i++)
    {
        if (!strcmp(app.kept_panes[i]->block_id, place->block_id))
        {
            return app.kept_panes[i];
        }
    }
    return pane_by_id(place->block_id);
}

// the same place, tracked again on its own
static MarkPlace mark_place_copy(const MarkPlace *place)
{
    MarkPlace copy = *place;
    copy.ref = NULL;
    Point at;
    Pane *pane = mark_pane(place);
    if (pane && pane->term && mark_place_tracked(place, &at))
    {
        copy.ref = mark_track(pane->term, at);
        if (!copy.ref)
        {
            mark_place_keep(&copy, pane->term, at);
        }
    }
    return copy;
}

// the place keeps its line by its text: its pane goes
static void mark_place_detach(MarkPlace *place, GhosttyTerminal term)
{
    Point at;
    if (mark_place_tracked(place, &at))
    {
        mark_place_keep(place, term, at);
    }
    mark_place_free(place);
}

// the row of a terminal whose text is line, the nearest to row guess, at most MARK_ROWS_MAX from it (-1: none)
static s32 mark_find_line(GhosttyTerminal term, s32 rows, s32 guess, const char *line)
{
    char text[MARK_LINE_BYTES];
    for (s32 distance = 0; distance < MIN(rows, MARK_ROWS_MAX); distance++)
    {
        s32 above = guess - distance, below = guess + distance;
        if (above < 0 && below >= rows)
        {
            break;
        }
        if (above >= 0)
        {
            mark_row_text(term, above, text, sizeof text);
            if (!strcmp(text, line))
            {
                return above;
            }
        }
        if (distance && below < rows)
        {
            mark_row_text(term, below, text, sizeof text);
            if (!strcmp(text, line))
            {
                return below;
            }
        }
    }
    return -1;
}

// Where a place is in its pane (here): tracked, or found again by its line's text (and tracked from then). found_only:
// false if its line isn't there (yet), else the row it was at. False for a place that is the pane only.
static bool mark_place_point(MarkPlace *place, const Pane *pane, bool found_only, Point *at)
{
    if (!place->has_point || !pane->term)
    {
        return false;
    }
    const Pane *own = mark_pane(place);
    own = own && own->term ? own : pane;
    if (mark_place_tracked(place, at))
    {
        at->y = mark_row_in(own, pane, at->y);
        return true;
    }
    mark_place_free(place); // (its text went: what it kept, if anything)
    s32 rows = mark_rows(pane->term), guess = MAX(rows - 1 - place->rows_from_end, 0);
    s32 found = place->line[0] ? mark_find_line(pane->term, rows, guess, place->line) : -1;
    if (found < 0)
    {
        if (found_only)
        {
            return false;
        }
        found = guess;
    }
    *at = (Point){place->x, found};
    place->ref = mark_track(own->term, (Point){at->x, mark_row_in(pane, own, at->y)});
    return true;
}

// the same pane and line (a jump there twice is kept once)
static bool mark_place_same(const MarkPlace *a, const MarkPlace *b)
{
    if (strcmp(a->block_id, b->block_id) || a->has_point != b->has_point)
    {
        return false;
    }
    if (!a->has_point)
    {
        return true;
    }
    Point at_a, at_b;
    bool tracked_a = mark_place_tracked(a, &at_a), tracked_b = mark_place_tracked(b, &at_b);
    if (tracked_a || tracked_b)
    {
        return tracked_a && tracked_b && at_a.y == at_b.y;
    }
    return a->rows_from_end == b->rows_from_end && !strcmp(a->line, b->line);
}

// a place's line (1 from the top of its text) and column, and its text; line 0 when its pane isn't here
static void mark_place_describe(MarkPlace *place, MarkInfo *info)
{
    copy_text(info->session_id, sizeof info->session_id, place->session_id);
    copy_text(info->block_id, sizeof info->block_id, place->block_id);
    info->line = 0, info->x = place->x;
    copy_text(info->text, sizeof info->text, place->line);
    Pane *pane = mark_pane(place);
    Point at;
    if (pane && pane->term && (pane->kept || !strcmp(place->session_id, app.session_id)) &&
        mark_place_point(place, pane, false, &at))
    {
        info->line = at.y + 1, info->x = at.x;
        mark_row_text(pane->term, at.y, info->text, sizeof info->text);
    }
}

static void mark_pane_gone(Pane *pane)
{
    if (!pane->term)
    {
        return;
    }
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        Mark *mark = &mark_state.marks[i];
        if (!strcmp(mark->place.block_id, pane->block_id))
        {
            mark->changed |= mark->place.ref != NULL; // (where it is now is known: written, for the next start)
            mark_place_detach(&mark->place, pane->term);
        }
    }
    for (s32 i = 0; i < mark_state.jump_count; i++)
    {
        if (!strcmp(mark_state.jumps[i].block_id, pane->block_id))
        {
            mark_place_detach(&mark_state.jumps[i], pane->term);
        }
    }
    if (!strcmp(mark_state.context.block_id, pane->block_id))
    {
        mark_place_detach(&mark_state.context, pane->term);
    }
    if (mark_state.pending.on && !strcmp(mark_state.pending.place.block_id, pane->block_id))
    {
        mark_place_detach(&mark_state.pending.place, pane->term);
        mark_state.pending.resolved = false;
    }
}

// ---------------------------------------------------------------------------
// the marks in the data folder (marks.json): {"marks": [{name, session, pane, x, from_end, line}]}, the oldest first

// an entry of the file is the mark here: a letter A-Z, or a-z of the same buffer
static bool mark_is_entry(const Mark *mark, const char *name, const char *block_id)
{
    return mark->name == name[0] && (mark_is_global((u32)name[0]) || !strcmp(mark->place.block_id, block_id));
}

static bool mark_entry_is_changed(const char *name, const char *block_id)
{
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        if (mark_state.marks[i].changed && mark_is_entry(&mark_state.marks[i], name, block_id))
        {
            return true;
        }
    }
    return false;
}

static void mark_write_entry(Buffer *b, const Mark *mark)
{
    MarkPlace kept = mark->place;
    Pane *pane = mark_pane(&kept);
    Point at;
    if (pane && pane->term && mark_place_tracked(&kept, &at))
    {
        mark_place_keep(&kept, pane->term, at);
    }
    char name[2] = {mark->name, 0};
    buffer_append_text(b, "{\"name\":");
    json_quote_str(b, name);
    json_kv(b, "session", kept.session_id);
    json_kv(b, "pane", kept.block_id);
    buffer_printf(b, ",\"x\":%d,\"from_end\":%d", kept.x, kept.rows_from_end);
    json_kv(b, "line", kept.line);
    buffer_append_byte(b, '}');
}

// the marks changed here, among the file's others (another rextty may have written it since we read it)
static void mark_file_write(void)
{
    char dir[512], path[600];
    s32 changed_count = 0, local_count = 0;
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        const Mark *mark = &mark_state.marks[i];
        bool changed = mark->changed && mark_is_saved((u32)mark->name);
        changed_count += changed;
        local_count += changed && !mark->deleted && mark_is_local((u32)mark->name);
    }
    if (app_clean || !changed_count || !data_dir("", dir, sizeof dir))
    {
        return;
    }
    file_make_dirs(dir, 0700);
    snprintf(path, sizeof path, "%s/marks.json", dir);
    s32 lock = file_lock(path);
    ArenaTemp scratch = scratch_begin(NULL);
    Buffer b = {.arena = scratch.arena};
    u64 size = 0;
    const char *text = file_read(scratch.arena, path, &size);
    Json *root = text ? json_parse(text, size) : NULL;
    const Json **kept = arena_push_array(scratch.arena, const Json *, size / 2 + 1); // (an entry is more than 2 bytes)
    s32 kept_count = 0;
    for (const Json *m = json_first(root, "marks"); m; m = m->next)
    {
        const char *name = json_get_str(m, "name", "");
        if (strlen(name) == 1 && mark_is_saved((u32)name[0]) &&
            !mark_entry_is_changed(name, json_get_str(m, "pane", "")))
        {
            kept[kept_count++] = m;
            local_count += mark_is_local((u32)name[0]);
        }
    }
    s32 excess = local_count - MARK_SAVED_MAX; // (so many a-z go, the oldest)
    bool first = true;
    buffer_append_text(&b, "{\"marks\":[");
    for (s32 i = 0; i < kept_count; i++)
    {
        if (mark_is_local((u32)json_get_str(kept[i], "name", "")[0]) && excess-- > 0)
        {
            continue;
        }
        buffer_append_text(&b, first ? "" : ",");
        json_write(&b, kept[i]);
        first = false;
    }
    json_free(root);
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        const Mark *mark = &mark_state.marks[i];
        if (!mark->changed || mark->deleted || !mark_is_saved((u32)mark->name) ||
            (mark_is_local((u32)mark->name) && excess-- > 0))
        {
            continue;
        }
        buffer_append_text(&b, first ? "" : ",");
        mark_write_entry(&b, mark);
        first = false;
    }
    buffer_append_text(&b, "]}\n");
    if (!data_file_write("marks.json", (const char *)b.p, b.len, path, sizeof path))
    {
        log_message("marks: can't write %s", path);
    }
    if (lock >= 0)
    {
        close(lock); // (and the lock with it)
    }
    scratch_end(scratch);
}

// the marks called deleted go, here and from the file
static void mark_drop_deleted(void)
{
    mark_file_write();
    s32 kept = 0;
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        if (mark_state.marks[i].deleted)
        {
            mark_place_free(&mark_state.marks[i].place);
        }
        else
        {
            mark_state.marks[kept++] = mark_state.marks[i];
        }
    }
    mark_state.mark_count = kept;
}

static Mark *mark_push(void)
{
    if (!mark_state.arena)
    {
        mark_state.arena = arena_create(16 * 1024);
    }
    for (s32 i = 0; mark_state.mark_count >= MARK_COUNT_MAX && i < mark_state.mark_count; i++)
    {
        Mark *old = &mark_state.marks[i];
        if (mark_is_local((u8)old->name) && !mark_pane(&old->place))
        {
            mark_place_free(&old->place);
            mark_state.mark_count--;
            memmove(old, old + 1, sizeof *old * (u64)(mark_state.mark_count - i));
            break;
        }
    }
    Mark *mark = arena_array_push(mark_state.arena, mark_state.marks, mark_state.mark_count, mark_state.mark_capacity);
    *mark = (Mark){0};
    return mark;
}

// the marks of the last run, once
static void mark_file_read(void)
{
    if (mark_state.file_was_read)
    {
        return;
    }
    mark_state.file_was_read = true;
    char dir[512], path[600];
    if (app_clean || !data_dir("", dir, sizeof dir))
    {
        return;
    }
    snprintf(path, sizeof path, "%s/marks.json", dir);
    ArenaTemp scratch = scratch_begin(NULL);
    u64 size = 0;
    const char *text = file_read(scratch.arena, path, &size);
    Json *root = text ? json_parse(text, size) : NULL;
    for (const Json *m = json_first(root, "marks"); m; m = m->next)
    {
        const char *name = json_get_str(m, "name", "");
        if (strlen(name) != 1 || !mark_is_saved((u32)name[0]))
        {
            continue;
        }
        Mark *mark = mark_push();
        mark->name = name[0];
        mark->place.has_point = true;
        copy_text(mark->place.session_id, sizeof mark->place.session_id, json_get_str(m, "session", ""));
        copy_text(mark->place.block_id, sizeof mark->place.block_id, json_get_str(m, "pane", ""));
        mark->place.x = (s32)json_get_int(m, "x", 0, 0, 65535);
        mark->place.rows_from_end = (s32)json_get_int(m, "from_end", 0, 0, INT32_MAX);
        copy_text(mark->place.line, sizeof mark->place.line, json_get_str(m, "line", ""));
    }
    if (root)
    {
        json_free(root);
    }
    scratch_end(scratch);
}

// ---------------------------------------------------------------------------
// marks

// mark name of a pane (block_id: any pane, for a global one)
static Mark *mark_find(u32 name, const char *block_id)
{
    mark_file_read();
    bool global = mark_is_global(name);
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        Mark *mark = &mark_state.marks[i];
        if ((u32)mark->name == name && (global || !strcmp(mark->place.block_id, block_id)))
        {
            return mark;
        }
    }
    return NULL;
}

static s32 mark_set_at(u32 name, Pane *pane, Point at)
{
    if (name == '\'' || name == '`')
    { // (m' sets where '' goes)
        mark_place_free(&mark_state.context);
        mark_state.context = mark_place_make(pane, true, at);
        return 0;
    }
    if (!mark_is_local(name) && !mark_is_global(name))
    {
        fail("mark: a letter (a-z: this buffer's, A-Z: any buffer's), not %c", name < 0x80 ? (char)name : '?');
        return -1;
    }
    Mark *mark = mark_find(name, pane->buffer_id);
    if (!mark)
    {
        mark = mark_push();
        mark->name = (char)name;
    }
    mark_place_free(&mark->place);
    mark->place = mark_place_make(pane, true, at);
    mark->changed = true;
    if (mark_is_saved(name))
    {
        mark_file_write();
    }
    return 0;
}

static s32 mark_set(u32 name)
{
    Pane *pane;
    Point at;
    if (!normal_where(&pane, &at))
    {
        fail("mark: in normal mode");
        return -1;
    }
    if (name == '"')
    {
        fail("mark: \" is set by leaving a window");
        return -1;
    }
    return mark_set_at(name, pane, at);
}

// the place of mark name for a pane (', `: where the last jump came from); NULL if it isn't set
static MarkPlace *mark_place_of(u32 name, const char *block_id)
{
    if (name == '\'' || name == '`')
    {
        return mark_state.context.block_id[0] ? &mark_state.context : NULL;
    }
    Mark *mark = mark_is_local(name) || mark_is_global(name) ? mark_find(name, block_id) : NULL;
    return mark ? &mark->place : NULL;
}

static MarkWhere mark_where(u32 name, Point *at)
{
    Pane *pane;
    Point cursor;
    if (!normal_where(&pane, &cursor))
    {
        return MARK_UNSET;
    }
    MarkPlace *place = mark_place_of(name, pane->buffer_id);
    if (!place)
    {
        return MARK_UNSET;
    }
    if (strcmp(place->block_id, pane->buffer_id) || strcmp(place->session_id, app.session_id))
    {
        return MARK_ELSEWHERE;
    }
    return mark_place_point(place, pane, false, at) ? MARK_HERE : MARK_UNSET;
}

// ---------------------------------------------------------------------------
// going to a place: at once in the pane NORMAL mode is on, else once its pane is focused and has its text

static void jump_pending_end(void)
{
    mark_place_free(&mark_state.pending.place);
    mark_state.pending.on = false;
    mark_state.moving = false;
}

static f64 jump_tick(void)
{
    if (!mark_state.pending.on)
    {
        return 0;
    }
    f64 now = time_now_ms(), waited = now - mark_state.pending.since;
    if (waited > JUMP_WAIT_MS)
    {
        jump_pending_end(); // (its pane never came)
        return 0;
    }
    MarkPlace *place = &mark_state.pending.place;
    Pane *pane = pane_focused();
    if (strcmp(app.session_id, place->session_id) || !pane || strcmp(pane->buffer_id, place->block_id) || !pane->term)
    {
        return 0; // (its pane's coming ticks)
    }
    if (app.mode != MODE_NORMAL)
    {
        mode_set(MODE_NORMAL);
    }
    normal_sync(); // (NORMAL mode on the pane focused now)
    if (!place->has_point)
    {
        jump_pending_end();
        return 0;
    }
    Point at = mark_state.pending.at;
    if (!mark_state.pending.resolved)
    {
        if (pane_history_pending(pane))
        {
            return 0; // (its line may be in the history still coming)
        }
        s32 rows = mark_rows(pane->term);
        bool grew = rows != mark_state.pending.rows;
        if (grew)
        {
            mark_state.pending.rows = rows, mark_state.pending.rows_since = now;
        }
        f64 came_at = MIN(mark_state.pending.rows_since + JUMP_STILL_MS, mark_state.pending.since + JUMP_TEXT_MS);
        if ((now < came_at && !grew) || !mark_place_point(place, pane, now < came_at, &at))
        {
            return came_at; // (its line may still be coming)
        }
    }
    normal_go_to(at, mark_state.pending.first_char);
    jump_pending_end();
    return 0;
}

// go to a place (a copy is kept while it waits); -1 and fail
static s32 jump_go(const MarkPlace *place, bool first_char)
{
    bool here = !strcmp(place->session_id, app.session_id);
    Pane *pane = here ? pane_by_id(view_window_of(place->block_id)) : NULL;
    if (here && !pane)
    {
        fail("that buffer is gone");
        return -1;
    }
    jump_pending_end();
    mark_state.pending.on = true;
    mark_state.pending.first_char = first_char;
    mark_state.pending.since = time_now_ms();
    mark_state.pending.rows = -1;
    mark_state.pending.place = mark_place_copy(place); // (tracked, or its line's text: to find in a pane shown later)
    // (found in its pane, if it is here: by the copy, which has its own tracking. What place tracks is its owner's)
    mark_state.pending.resolved =
        pane && place->has_point && mark_place_point(&mark_state.pending.place, pane, false, &mark_state.pending.at);
    mark_state.moving = true;
    if (!here || strcmp(app.focused_buffer, place->block_id))
    {
        navigation_defer_switch(place->session_id, place->block_id);
    }
    jump_tick(); // (at once when it is here)
    return 0;
}

static s32 mark_go(u32 name, bool first_char)
{
    Pane *pane = pane_focused();
    MarkPlace *place = mark_place_of(name, pane ? pane->buffer_id : "");
    if (!place)
    {
        fail("mark not set: %c", name < 0x80 ? (char)name : '?');
        return -1;
    }
    MarkPlace target = mark_place_copy(place); // (storing this jump replaces '')
    jump_store_here();
    s32 result = jump_go(&target, first_char);
    mark_place_free(&target);
    return result;
}

// ---------------------------------------------------------------------------
// the jump list

// where the user is: NORMAL mode's cursor, or the focused pane (no pane: false)
static bool jump_here(MarkPlace *place)
{
    Pane *pane;
    Point at;
    if (normal_where(&pane, &at))
    {
        *place = mark_place_make(pane, !help_pane_is(pane), at); // (the help's own jumps are its own: help-back)
        return true;
    }
    pane = pane_focused();
    if (!pane)
    {
        return false;
    }
    *place = mark_place_make(pane, false, (Point){0});
    return true;
}

// a place goes on the list (taken: the list owns it), and is where '' goes
static void jump_store(MarkPlace place)
{
    if (mark_state.moving)
    {
        mark_place_free(&place);
        return;
    }
    mark_place_free(&mark_state.context);
    mark_state.context = mark_place_copy(&place);
    for (s32 i = 0; i < mark_state.jump_count; i++)
    {
        if (mark_place_same(&mark_state.jumps[i], &place))
        { // (once: the older one goes)
            mark_place_free(&mark_state.jumps[i]);
            memmove(&mark_state.jumps[i], &mark_state.jumps[i + 1],
                    (u64)(mark_state.jump_count - i - 1) * sizeof mark_state.jumps[0]);
            mark_state.jump_count--, i--;
        }
    }
    if (mark_state.jump_count == JUMP_MAX)
    {
        mark_place_free(&mark_state.jumps[0]);
        memmove(&mark_state.jumps[0], &mark_state.jumps[1], (JUMP_MAX - 1) * sizeof mark_state.jumps[0]);
        mark_state.jump_count--;
    }
    mark_state.jumps[mark_state.jump_count++] = place;
    mark_state.jump_index = mark_state.jump_count;
}

static void jump_store_here(void)
{
    MarkPlace place;
    if (jump_here(&place))
    {
        jump_store(place);
    }
}

static void jump_store_at(Point at)
{
    Pane *pane;
    Point cursor;
    if (normal_where(&pane, &cursor))
    {
        jump_store(mark_place_make(pane, !help_pane_is(pane), at));
    }
}

static void jump_focus_left(const char *block_id)
{
    Pane *pane = block_id[0] ? pane_by_id(block_id) : NULL;
    if (!pane || mark_state.moving)
    {
        return;
    }
    Pane *normal_pane_now;
    Point at;
    bool in_normal = normal_where(&normal_pane_now, &at) && normal_pane_now == pane && !help_pane_is(pane);
    jump_store(mark_place_make(pane, in_normal, at));
}

// an entry whose pane is closed (in this session) goes from the list; true if it went
static bool jump_drop_closed(s32 i)
{
    MarkPlace *place = &mark_state.jumps[i];
    if (strcmp(place->session_id, app.session_id) || pane_by_id(place->block_id))
    {
        return false;
    }
    mark_place_free(place);
    memmove(place, place + 1, (u64)(mark_state.jump_count - i - 1) * sizeof mark_state.jumps[0]);
    mark_state.jump_count--;
    if (mark_state.jump_index > i)
    {
        mark_state.jump_index--;
    }
    return true;
}

// count entries back (negative) or forward from the one shown, skipping closed panes' entries
static s32 jump_move(s32 count)
{
    if (count < 0 && mark_state.jump_index == mark_state.jump_count)
    { // (from the newest place: kept, so that <C-i> comes back to it)
        jump_store_here();
        mark_state.jump_index = mark_state.jump_count - 1;
    }
    s32 target = mark_state.jump_index;
    for (s32 step = 0; step < (count < 0 ? -count : count);)
    {
        target += count < 0 ? -1 : 1;
        if (target < 0 || target >= mark_state.jump_count)
        {
            notify(false, count < 0 ? "no further back" : "no further forward");
            return 0;
        }
        if (jump_drop_closed(target))
        {
            target -= count < 0 ? 0 : 1; // (the next one moved into its place)
            continue;
        }
        step++;
    }
    mark_state.jump_index = target;
    MarkPlace place = mark_state.jumps[target];
    return jump_go(&place, false);
}

static s32 jump_back(s32 count)
{
    return jump_move(-MAX(count, 1));
}

static s32 jump_forward(s32 count)
{
    return jump_move(MAX(count, 1));
}

// ---------------------------------------------------------------------------
// lists, for :marks, :jumps and Lua

static s32 mark_list(Arena *arena, const char *block_id, MarkInfo **items)
{
    mark_file_read();
    s32 count = 0;
    *items = arena_push_array(arena, MarkInfo, (u64)mark_state.mark_count + 1);
    for (const char *name = mark_order; *name; name++)
    {
        MarkPlace *place = NULL;
        if (*name == '\'')
        {
            place = mark_state.context.block_id[0] && (!block_id || !strcmp(mark_state.context.block_id, block_id))
                        ? &mark_state.context
                        : NULL;
            if (place)
            {
                MarkInfo *info = &(*items)[count++];
                info->name = '\'';
                mark_place_describe(place, info);
            }
            continue;
        }
        for (s32 i = 0; i < mark_state.mark_count; i++)
        {
            Mark *mark = &mark_state.marks[i];
            if (mark->name == *name &&
                (mark_is_global((u32)mark->name) || !block_id || !strcmp(mark->place.block_id, block_id)))
            {
                MarkInfo *info = &(*items)[count++];
                info->name = mark->name;
                mark_place_describe(&mark->place, info);
            }
        }
    }
    return count;
}

static s32 jump_list(Arena *arena, MarkInfo **items, s32 *current)
{
    *items = arena_push_array(arena, MarkInfo, (u64)mark_state.jump_count + 1);
    for (s32 i = 0; i < mark_state.jump_count; i++)
    {
        mark_place_describe(&mark_state.jumps[i], &(*items)[i]);
    }
    *current = mark_state.jump_index;
    return mark_state.jump_count;
}

static bool mark_delete(u32 name, const char *block_id)
{
    if (name == '\'' || name == '`')
    {
        bool had = mark_state.context.block_id[0] != 0;
        mark_place_free(&mark_state.context);
        mark_state.context = (MarkPlace){0};
        return had;
    }
    Mark *mark = mark_is_local(name) || mark_is_global(name) ? mark_find(name, block_id) : NULL;
    if (!mark)
    {
        return false;
    }
    mark->changed = mark->deleted = true;
    mark_drop_deleted();
    return true;
}

static void mark_session_blocks(const char *session_id, const Json *blocks)
{
    mark_file_read();
    bool any_gone = false;
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        Mark *mark = &mark_state.marks[i];
        if (mark->changed || !mark_is_local((u32)mark->name) || strcmp(mark->place.session_id, session_id) != 0)
        {
            continue; // (one set in this run stays: `:undo` can bring its buffer back)
        }
        const Json *block = blocks;
        while (block && strcmp(json_get_str(block, "block_id", ""), mark->place.block_id) != 0)
        {
            block = block->next;
        }
        if (!block)
        {
            mark->changed = mark->deleted = any_gone = true;
        }
    }
    if (any_gone)
    {
        mark_drop_deleted();
    }
}

#define MARK_ROW_TITLES " line:col\tbuffer\ttext"

// a row of :marks or :jumps: the mark (or how far the jump is), the place, the buffer (its number, as :ls's, and
// program) and the line's text
static void mark_add_row(const char *id, const char *head, const MarkInfo *info)
{
    const char *title = title_get(info->block_id);
    const Pane *pane = pane_by_id(info->block_id);
    char line[16] = "-", place[32], buffer[240];
    if (info->line)
    {
        snprintf(line, sizeof line, "%d", info->line);
    }
    snprintf(place, sizeof place, "%5s:%d", line, info->x);
    if (pane)
    {
        snprintf(buffer, sizeof buffer, "%d %.100s", pane->number, title ? title : "");
    }
    else
    { // (another session's: numbers are of the one shown)
        snprintf(buffer, sizeof buffer, "%s %.100s", target_short_id(info->block_id), title ? title : "");
    }
    Buffer row = {.arena = choice.arena};
    picker_cell(&row, head);
    picker_cell(&row, place);
    picker_cell(&row, buffer);
    picker_cell(&row, info->text);
    buffer_append_byte(&row, 0);
    choice_add(id, (char *)row.p);
}

static void mark_on_pick(s32 index)
{
    clear_error();
    u32 name = (u8)choice.ids[index][0];
    Point at;
    if (mark_where(name, &at) == MARK_HERE)
    {
        jump_store_here();
        normal_go_to(at, false);
    }
    else if (mark_go(name, false))
    {
        notify_failure(NULL);
    }
}

static s32 mark_delete_named(const char *names);

static void marks_delete(void *context, const PickerRows *rows)
{
    picker_each(rows, mark_delete_named, "deleted", "mark");
}

// :marks, Neovim's: this pane's marks and the global ones, to go to one
static s32 command_marks(Args *a)
{
    Pane *pane = pane_focused();
    ArenaTemp scratch = scratch_begin(NULL);
    MarkInfo *items;
    s32 count = mark_list(scratch.arena, pane ? pane->buffer_id : "", &items);
    choice_begin();
    for (s32 i = 0; i < count; i++)
    {
        char id[2] = {items[i].name, 0};
        mark_add_row(id, id, &items[i]);
    }
    scratch_end(scratch);
    return choice_open((PickerOptions){.prompt = "mark ",
                                       .titles = "mark\t" MARK_ROW_TITLES,
                                       .keys = {{"<CR>", "go to it"}, {"<C-x>", "delete it"}},
                                       .many = "<C-x>",
                                       .stays = "<C-x>",
                                       .act = marks_delete,
                                       .refresh = "marks"},
                       mark_on_pick, "no marks");
}

// the marks a :markdelete names (letters and ranges: a b, a-d, A), deleted; -1 and fail
static s32 mark_delete_named(const char *names)
{
    Pane *pane = pane_focused();
    const char *block_id = pane ? pane->buffer_id : "";
    for (const char *s = names; *s; s++)
    {
        if (*s == ' ')
        {
            continue;
        }
        u32 first = (u8)*s, last = first;
        if (s[1] == '-' && s[2] && s[2] != ' ')
        {
            last = (u8)s[2], s += 2;
            if (!((mark_is_global(first) && mark_is_global(last)) ||
                  (first >= 'a' && first <= 'z' && last >= 'a' && last <= 'z')) ||
                last < first)
            {
                fail("markdelete: a range is of letters of one case: a-d, A-D");
                return -1;
            }
        }
        if (!mark_is_local(first) && !mark_is_global(first) && first != '\'' && first != '`')
        {
            fail("markdelete: marks are letters (a b, a-d, A), \" [ ] < > and '");
            return -1;
        }
        for (u32 name = first; name <= last; name++)
        {
            mark_delete(name, block_id);
        }
    }
    return 0;
}

static void mark_on_delete_prompt(void *context, s32 index, const char *text, const char *key)
{
    if (text && *text)
    {
        clear_error();
        if (mark_delete_named(text))
        {
            notify_failure(NULL);
        }
    }
}

static s32 command_markdelete(Args *a)
{
    if (!a->rest || !*a->rest)
    {
        prompt_open("delete marks: ", "", false, mark_on_delete_prompt, NULL, 0);
        return 0;
    }
    return mark_delete_named(a->rest);
}

static void jump_on_pick(s32 index)
{
    if (index >= mark_state.jump_count)
    {
        return;
    }
    clear_error();
    mark_state.jump_index = index;
    MarkPlace place = mark_state.jumps[index];
    if (jump_go(&place, false))
    {
        notify_failure(NULL);
    }
}

// :jumps, Neovim's: the jump list, newest last, > on the place shown, to go to one
static s32 command_jumps(Args *a)
{
    ArenaTemp scratch = scratch_begin(NULL);
    MarkInfo *items;
    s32 current;
    s32 count = jump_list(scratch.arena, &items, &current);
    choice_begin();
    for (s32 i = 0; i < count; i++)
    {
        char id[16], head[16];
        snprintf(id, sizeof id, "%d", i);
        snprintf(head, sizeof head, "%c%3d", i == current ? '>' : ' ', i < current ? current - i : i - current);
        mark_add_row(id, head, &items[i]);
    }
    scratch_end(scratch);
    return choice_open(
        (PickerOptions){.prompt = "jump ", .titles = "jump\t" MARK_ROW_TITLES, .keys = {{"<CR>", "go to it"}}},
        jump_on_pick, "no jumps");
}

static s32 command_jumpclear(Args *a)
{
    for (s32 i = 0; i < mark_state.jump_count; i++)
    {
        mark_place_free(&mark_state.jumps[i]);
    }
    mark_state.jump_count = mark_state.jump_index = 0;
    return 0;
}

static void mark_free(void)
{
    mark_file_write();
    for (s32 i = 0; i < mark_state.mark_count; i++)
    {
        mark_place_free(&mark_state.marks[i].place);
    }
    command_jumpclear(NULL);
    mark_place_free(&mark_state.context);
    jump_pending_end();
    arena_release(mark_state.arena);
    memset(&mark_state, 0, sizeof mark_state);
}
