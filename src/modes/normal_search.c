// Searching a pane's text, scrollback included (libghostty-vt's search, for which the case of ASCII letters doesn't
// matter). As with Neovim's 'smartcase', a capital letter typed after / or ? makes the case matter.

static void normal_matches_clear(void)
{
    arena_release(normal_state.match_arena);
    normal_state.match_arena = NULL;
    normal_state.match_start = normal_state.match_end = NULL;
    normal_state.match_count = 0;
    normal_state.cur_match = -1;
}

static void normal_search_close(void)
{
    if (normal_state.search)
    {
        ghostty_search_free(normal_state.search);
    }
    normal_state.search = NULL;
    normal_matches_clear();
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

static bool normal_has_capital(const char *text)
{
    for (; *text; text++)
    {
        if (*text >= 'A' && *text <= 'Z')
        {
            return true;
        }
    }
    return false;
}

// A match has the needle's case. The search compared all the rest, so its ASCII letters are the needle's, in order.
static bool normal_match_has_case(const GhosttySelection *match, Point at, Point end, const char *needle)
{
    GhosttyGridRef ref = match->start;
    for (;; at.x++)
    {
        if (at.x >= normal_width)
        { // (it goes on in the row it wraps to)
            at = (Point){0, at.y + 1};
            if (!normal_grid_ref(0, at.y, &ref))
            {
                return true;
            }
        }
        if (normal_point_compare(at, end) > 0)
        {
            return true;
        }
        ref.x = (u16)at.x;
        GhosttyCell cell;
        u32 codepoint = 0;
        if (ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
        {
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &codepoint);
        }
        if (codepoint >= 0x80 || !isalpha((s32)codepoint))
        {
            continue;
        }
        while (*needle && ((u8)*needle >= 0x80 || !isalpha((u8)*needle)))
        {
            needle++;
        }
        if (*needle && (u32)*needle++ != codepoint)
        {
            return false;
        }
    }
}

// match_case: only the matches with the needle's case
static void normal_search_run(const char *needle, bool match_case)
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
            if (normal_point_of(&b.ptr[i].start, &s0) && normal_point_of(&b.ptr[i].end, &e0) &&
                (!match_case || normal_match_has_case(&b.ptr[i], s0, e0, needle)))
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
    normal_search_run(text, text && normal_has_capital(text));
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
        normal_search_run(NULL, false);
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
        normal_state.want_x = normal_state.cur.x;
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
    char word[256];
    if (normal_class(normal_state.cur, false) != 1 || !normal_word_under_cursor(false, word, sizeof word))
    {
        notify(true, "no word under the cursor");
        return;
    }
    normal_state.search_back = backward;
    normal_search_run(word, false); // (* and #: Neovim's ignore 'smartcase' too)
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
