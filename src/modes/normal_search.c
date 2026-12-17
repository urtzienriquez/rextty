// Searching a pane's text, scrollback included (libghostty-vt's search: case doesn't matter for ASCII letters).

static void normal_matches_clear(void)
{
    arena_release(normal_state.match_arena);
    normal_state.match_arena = NULL;
    normal_state.match_start = normal_state.match_end = NULL;
    normal_state.match_count = 0;
    normal_state.cur_match = -1;
}

static bool normal_point_of(const GhosttyGridRef *ref, Point *out)
{
    GhosttyPointCoordinate c;
    if (ghostty_terminal_point_from_grid_ref(normal_term, ref, GHOSTTY_POINT_TAG_SCREEN, &c) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    out->x = c.x, out->y = (s32)c.y;
    return true;
}

static void normal_search_run(const char *needle)
{
    normal_matches_clear();
    normal_pane->redraw = normal_pane->dirty = true;
    if (!needle || !*needle)
    {
        if (normal_state.search)
        {
            ghostty_search_set(normal_state.search, GHOSTTY_SEARCH_OPT_NEEDLE, NULL);
        }
        return;
    }
    if (!normal_state.search && ghostty_search_new(NULL, &normal_state.search, normal_term) != GHOSTTY_SUCCESS)
    {
        normal_state.search = NULL;
        return;
    }
    GhosttyString s = {(const u8 *)needle, strlen(needle)};
    ghostty_search_set(normal_state.search, GHOSTTY_SEARCH_OPT_NEEDLE, &s);
    if (ghostty_search_run(normal_state.search) != GHOSTTY_SUCCESS)
    {
        return;
    }
    GhosttySelectionBuffer b = {.ptr = NULL, .cap = 0, .len = 0};
    GhosttyResult r = ghostty_search_get(normal_state.search, GHOSTTY_SEARCH_DATA_MATCHES, &b);
    if (r != GHOSTTY_OUT_OF_SPACE && r != GHOSTTY_SUCCESS)
    {
        return;
    }
    if (!b.len)
    {
        return;
    }
    u64 n = b.len;
    ArenaTemp scratch = scratch_begin(NULL);
    b.ptr = arena_push_array(scratch.arena, GhosttySelection, n);
    b.cap = n;
    if (ghostty_search_get(normal_state.search, GHOSTTY_SEARCH_DATA_MATCHES, &b) == GHOSTTY_SUCCESS)
    {
        normal_state.match_arena = arena_create(sizeof(Point) * 2 * b.len + 256);
        normal_state.match_start = arena_push_array(normal_state.match_arena, Point, b.len);
        normal_state.match_end = arena_push_array(normal_state.match_arena, Point, b.len);
        for (u64 i = b.len; i-- > 0;)
        { // (they come newest first: we keep them in order)
            Point s0, e0;
            if (normal_point_of(&b.ptr[i].start, &s0) && normal_point_of(&b.ptr[i].end, &e0))
            {
                normal_state.match_start[normal_state.match_count] = s0,
                normal_state.match_end[normal_state.match_count++] = e0;
            }
        }
    }
    scratch_end(scratch);
}

// the match after (or before) p, round the ends; -1 if none
static s32 normal_match_from(Point p, bool backward, bool include_here)
{
    if (!normal_state.match_count)
    {
        return -1;
    }
    if (!backward)
    {
        for (s32 i = 0; i < normal_state.match_count; i++)
        {
            s32 c = normal_point_compare(normal_state.match_start[i], p);
            if (c > 0 || (include_here && c == 0))
            {
                return i;
            }
        }
        return 0;
    }
    for (s32 i = normal_state.match_count - 1; i >= 0; i--)
    {
        s32 c = normal_point_compare(normal_state.match_start[i], p);
        if (c < 0 || (include_here && c == 0))
        {
            return i;
        }
    }
    return normal_state.match_count - 1;
}

static void normal_go_match(s32 i)
{
    if (i < 0)
    {
        return;
    }
    normal_state.cur_match = i;
    normal_state.cur = normal_state.match_start[i];
    normal_clamp(&normal_state.cur); // (the history may have lost rows since the search)
    normal_pane->redraw = true;
}

static void normal_on_search_changed(void *context, const char *text)
{
    (void)context;
    if (!normal_begin())
    {
        return;
    }
    normal_row_text.valid = false;
    normal_search_run(text);
    normal_state.cur = normal_state.saved;
    if (normal_state.match_count)
    {
        normal_go_match(normal_match_from(normal_state.saved, normal_state.search_back, false));
    }
    else
    {
        normal_scroll_to(normal_state.saved_off);
    }
    normal_show_cursor();
    if (normal_state.vmode)
    {
        normal_update_selection();
    }
    app.bar_dirty = true;
}

static void normal_on_search_done(void *context, s32 idx, const char *text, const char *key)
{
    (void)context, (void)idx, (void)key;
    normal_state.search_typing = false;
    if (!normal_begin())
    {
        return;
    }
    normal_row_text.valid = false;
    if (!text)
    { // cancelled: back where it started
        normal_search_run(NULL);
        normal_state.cur = normal_state.saved;
        normal_scroll_to(normal_state.saved_off);
        normal_show_cursor();
    }
    else if (*text && !normal_state.match_count)
    {
        notify(true, "not found: %s", text);
    }
    else if (*text)
    {
        jump_store_at(normal_state.saved); // (where / began: <C-o> goes back there)
    }
    if (normal_state.vmode)
    {
        normal_update_selection();
    }
    app.bar_dirty = true;
}

static void normal_search_open(bool backward)
{
    normal_state.search_back = backward;
    normal_state.saved = normal_state.cur;
    normal_state.saved_off = view_off;
    normal_state.search_typing = true;
    PickerOptions o = {
        .prompt = backward ? "?" : "/", .input = true, .changed = normal_on_search_changed, .history = "search"};
    picker_open(NULL, 0, &o, normal_on_search_done, NULL, 0);
}

static void normal_search_word(bool backward)
{
    Point a = normal_state.cur, b = normal_state.cur;
    if (normal_class(a, false) != 1)
    {
        notify(true, "no word under the cursor");
        return;
    }
    Point t = a;
    while (normal_back(&t) && t.y == normal_state.cur.y && normal_class(t, false) == 1)
    {
        a = t;
    }
    t = b;
    while (normal_step_forward(&t) && t.y == normal_state.cur.y && normal_class(t, false) == 1)
    {
        b = t;
    }
    char word[256];
    u64 n = 0;
    for (Point p = a; normal_point_compare(p, b) <= 0 && n + 4 < sizeof word;)
    {
        n += (u64)utf8_encode(normal_codepoint_at(p), word + n);
        if (!normal_step_forward(&p))
        {
            break;
        }
    }
    word[n] = 0;
    normal_state.search_back = backward;
    normal_search_run(word);
    normal_go_match(normal_match_from(normal_state.cur, backward, false));
}

// Where needle first appears in a terminal's text, scrollback included, with its case: a search of its own (NORMAL
// mode's is left as it is). False if nowhere.
static bool normal_search_first(GhosttyTerminal term, const char *needle, Point *at)
{
    GhosttySearch search = NULL;
    if (ghostty_search_new(NULL, &search, term) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    bool found = false;
    u64 needle_size = strlen(needle);
    GhosttyString text = {(const u8 *)needle, needle_size};
    ghostty_search_set(search, GHOSTTY_SEARCH_OPT_NEEDLE, &text);
    GhosttySelectionBuffer matches = {0};
    GhosttyResult r = ghostty_search_run(search) == GHOSTTY_SUCCESS
                          ? ghostty_search_get(search, GHOSTTY_SEARCH_DATA_MATCHES, &matches)
                          : GHOSTTY_INVALID_VALUE;
    if ((r == GHOSTTY_SUCCESS || r == GHOSTTY_OUT_OF_SPACE) && matches.len)
    {
        ArenaTemp scratch = scratch_begin(NULL);
        matches.cap = matches.len;
        matches.ptr = arena_push_array(scratch.arena, GhosttySelection, matches.cap);
        if (ghostty_search_get(search, GHOSTTY_SEARCH_DATA_MATCHES, &matches) == GHOSTTY_SUCCESS)
        {
            for (u64 i = matches.len; i-- > 0 && !found;) // (newest first: the last is the first in the text)
            {                                             // (the search ignores case: the text must match as it is)
                u64 size = 0;
                const char *match = normal_selection_text(scratch.arena, term, &matches.ptr[i], &size);
                GhosttyPointCoordinate c;
                if (match && size == needle_size && !memcmp(match, needle, size) &&
                    ghostty_terminal_point_from_grid_ref(term, &matches.ptr[i].start, GHOSTTY_POINT_TAG_SCREEN, &c) ==
                        GHOSTTY_SUCCESS)
                {
                    *at = (Point){c.x, (s32)c.y};
                    found = true;
                }
            }
        }
        scratch_end(scratch);
    }
    ghostty_search_free(search);
    return found;
}
