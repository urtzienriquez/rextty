// Searching a pane's text, scrollback included (libghostty-vt's search, for which the case of ASCII letters doesn't
// matter). As with Neovim's 'smartcase', a capital letter typed after / or ? makes the case matter.

static void normal_matches_clear(void)
{
    arena_release(normal_state.match_arena);
    normal_state.match_arena = NULL;
    normal_state.matches = NULL;
    normal_state.match_count = 0;
    normal_state.match_more = false;
    normal_state.cur_match = -1;
}

// A search is done a while at a time (a long history takes tens of ms, and is read again for each letter typed after
// /), and stops at so many matches: hostile output could make millions, at some 300 bytes each. They are the newest:
// what is above them is looked through when a key goes there, or it is drawn (normal_match_look).
#define SEARCH_MATCHES_MAX 100000
#define SEARCH_SLICE_MS 8
#define SEARCH_LOOK_MS 50   // the longest one look goes on for the count's +, after each letter typed
#define SEARCH_COUNT_MS 200 // the longest that n looks above the matches kept, and that 99999n goes on

static struct
{
    bool on;         // begun, and its matches not collected yet: the ones before it still show
    bool fed;        // it has read the terminal as it is now
    bool match_case; // only the matches with the needle's case
    Buffer needle;   // (libghostty keeps the one before when only the case differs)
} normal_searching;

// The last search is the newest line of the history that / has: it outlasts its highlights, NORMAL mode and rextty, as
// Neovim's. Whether it was made by * or #, for which the case doesn't matter:
static bool normal_search_any_case;

static void normal_search_close(void)
{
    normal_searching.on = false;
    buffer_free(&normal_searching.needle);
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

static void normal_search_begin(const char *needle, bool match_case)
{
    normal_searching.on = false;
    if (!needle || !*needle)
    {
        normal_matches_clear();
        normal_pane->redraw = normal_pane->dirty = true;
        if (normal_state.search)
        {
            ghostty_search_set(normal_state.search, GHOSTTY_SEARCH_OPT_NEEDLE, NULL);
        }
        return;
    }
    if (!normal_state.search && ghostty_search_new(NULL, &normal_state.search, normal_term) != GHOSTTY_SUCCESS)
    {
        normal_state.search = NULL;
        normal_matches_clear();
        return;
    }
    GhosttyString s = {(const u8 *)needle, strlen(needle)};
    ghostty_search_set(normal_state.search, GHOSTTY_SEARCH_OPT_NEEDLE, &s);
    normal_searching.on = true;
    normal_searching.fed = false;
    normal_searching.match_case = match_case;
    buffer_clear(&normal_searching.needle);
    buffer_append_text(&normal_searching.needle, needle);
}

// what is typed after / matches at p, and ends at the cell `end` (it goes on in the row that p's wraps to)
static bool normal_match_at(Point p, Point *end)
{
    const u8 *needle = normal_searching.needle.p;
    u64 left = normal_searching.needle.len;
    s32 width = MIN(normal_width, MAX_ROW_CELLS);
    while (left)
    {
        if (!normal_load_row(p.y) || (p.x >= width && !normal_row_text.wrap))
        {
            return false;
        }
        if (p.x >= width)
        {
            p = (Point){0, p.y + 1};
            continue;
        }
        u32 cell = normal_row_text.cp[p.x];
        if (normal_row_text.tail[p.x] || (!cell && p.x == width - 1 && normal_row_text.wrap))
        { // (a wide character's second half, or the place it left when it went to the next row)
            p.x++;
            continue;
        }
        if (!cell && !normal_row_text.wrap && p.x > normal_line_end(p.y))
        { // (nothing was written there: the line ended, as for libghostty's search)
            return false;
        }
        u32 cluster[32] = {cell ? cell : ' '};
        u64 count = 1;
        GhosttyGridRef ref;
        if (normal_row_text.more[p.x] &&
            (!normal_grid_ref(p.x, p.y, &ref) ||
             ghostty_grid_ref_graphemes(&ref, cluster, array_count(cluster), &count) != GHOSTTY_SUCCESS))
        {
            return false;
        }
        for (u64 i = 0; i < count && left; i++)
        {
            s32 size = 1;
            u32 wanted = (u32)utf8_decode(needle, left, &size), found = cluster[i];
            if (!normal_searching.match_case && wanted < 0x80 && found < 0x80)
            {
                wanted = (u32)tolower((s32)wanted), found = (u32)tolower((s32)found);
            }
            if (wanted != found)
            {
                return false;
            }
            needle += size, left -= (u64)size;
        }
        *end = p;
        p.x++;
    }
    return true;
}

// The first match (backward: the last) that starts in [from, to), read from the rows. For the text above the matches
// that are kept, where one is mostly near.
static bool normal_match_look(Point from, Point to, bool backward, Point *start, Point *end, f64 stop)
{
    s32 size = 1, width = MIN(normal_width, MAX_ROW_CELLS);
    if (!normal_searching.needle.len || normal_point_compare(from, to) >= 0)
    {
        return false;
    }
    u32 first = (u32)utf8_decode(normal_searching.needle.p, normal_searching.needle.len, &size);
    first = first < 0x80 ? (u32)tolower((s32)first) : first;
    s32 row_count = MIN(to.y, normal_rows - 1) - from.y + 1;
    for (s32 i = 0; i < row_count && time_now_ms() < stop; i++)
    {
        s32 y = backward ? from.y + row_count - 1 - i : from.y + i;
        s32 x0 = y == from.y ? from.x : 0, x1 = MIN(y == to.y ? to.x : width, width); // [x0, x1)
        GhosttyGridRef ref;
        if (x0 >= x1 || !normal_grid_ref(0, y, &ref))
        {
            continue;
        }
        for (s32 j = 0; j < x1 - x0; j++)
        {
            Point p = {backward ? x1 - 1 - j : x0 + j, y};
            GhosttyCell cell;
            u32 codepoint = 0;
            ref.x = (u16)p.x;
            if (ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
            {
                ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &codepoint);
            }
            codepoint = codepoint < 0x80 ? (u32)tolower((s32)codepoint) : codepoint;
            if ((codepoint ? codepoint : ' ') == first && normal_match_at(p, end))
            {
                *start = p;
                return true;
            }
        }
    }
    return false;
}

// where the matches that are kept begin: above it there can be more (match_more)
static Point normal_matches_from(void)
{
    return normal_state.match_count ? normal_state.matches[0].start : (Point){0, normal_rows};
}

static bool normal_has_matches(void)
{
    return normal_state.match_count || normal_state.match_more;
}

static s32 normal_match_order(const void *a, const void *b)
{
    return normal_point_compare(((const Match *)a)->start, ((const Match *)b)->start);
}

// the search's matches, first to last
static void normal_search_collect(void)
{
    normal_matches_clear();
    normal_pane->redraw = normal_pane->dirty = true;
    const char *needle = (const char *)normal_searching.needle.p;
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
        normal_state.match_arena = arena_create(sizeof(Match) * b.len + 256);
        normal_state.matches = arena_push_array(normal_state.match_arena, Match, b.len);
        bool in_order = true;
        for (u64 i = b.len; i-- > 0;)
        { // (they come newest first: we keep them in order)
            Point s0, e0;
            if (normal_point_of(&b.ptr[i].start, &s0) && normal_point_of(&b.ptr[i].end, &e0) &&
                (!normal_searching.match_case || normal_match_has_case(&b.ptr[i], s0, e0, needle)))
            {
                Match *match = &normal_state.matches[normal_state.match_count++];
                *match = (Match){s0, e0};
                in_order &= normal_state.match_count == 1 || normal_match_order(match - 1, match) < 0;
            }
        }
        if (!in_order)
        { // (a last line that is wrapped over many rows: the search finds what is in it twice)
            qsort(normal_state.matches, (u64)normal_state.match_count, sizeof(Match), normal_match_order);
            s32 kept = 0;
            for (s32 i = 0; i < normal_state.match_count; i++)
            {
                if (!i || normal_match_order(&normal_state.matches[kept - 1], &normal_state.matches[i]))
                {
                    normal_state.matches[kept++] = normal_state.matches[i];
                }
            }
            normal_state.match_count = kept;
        }
    }
    scratch_end(scratch);
    Point start, end; // (none of those kept may have the needle's case)
    f64 stop = time_now_ms() + SEARCH_LOOK_MS;
    normal_state.match_more =
        n >= SEARCH_MATCHES_MAX &&
        (normal_match_look((Point){0, 0}, normal_matches_from(), false, &start, &end, stop) || time_now_ms() >= stop);
}

// The search goes on until the time is `stop`. True: it is done, its matches are in normal_state.
static bool normal_search_continue(f64 stop)
{
    for (;;)
    {
        u64 found = 0;
        GhosttySearchStatus status = GHOSTTY_SEARCH_STATUS_COMPLETE;
        ghostty_search_get(normal_state.search, GHOSTTY_SEARCH_DATA_TOTAL_MATCHES, &found);
        ghostty_search_get(normal_state.search, GHOSTTY_SEARCH_DATA_STATUS, &status);
        if (normal_searching.fed && (status == GHOSTTY_SEARCH_STATUS_COMPLETE || found >= SEARCH_MATCHES_MAX))
        {
            break;
        }
        if (time_now_ms() >= stop)
        {
            return false;
        }
        GhosttyResult result = !normal_searching.fed || status == GHOSTTY_SEARCH_STATUS_FEED_REQUIRED
                                   ? ghostty_search_feed(normal_state.search)
                                   : ghostty_search_tick(normal_state.search, NULL);
        normal_searching.fed = true;
        if (result != GHOSTTY_SUCCESS)
        {
            break;
        }
    }
    normal_searching.on = false;
    normal_search_collect();
    return true;
}

// The match after (or before) p, round the ends, and its place among those kept (-1: it is above them). False if there
// is none.
static bool normal_match_from(Point p, bool backward, Point *start, s32 *index)
{
    const Point top = {0, 0}, kept = normal_matches_from();
    bool more = normal_state.match_more;
    s32 count = normal_state.match_count, low = 0, high = count; // the first that starts after p (backward: at p or on)
    while (low < high)
    {
        s32 middle = (low + high) / 2;
        s32 order = normal_point_compare(normal_state.matches[middle].start, p);
        if (order < 0 || (order == 0 && !backward))
        {
            low = middle + 1;
        }
        else
        {
            high = middle;
        }
    }
    Point end;
    f64 stop = time_now_ms() + SEARCH_COUNT_MS * 5;
    *index = -1;
    if (backward)
    {
        *index = low - 1;
        if (*index < 0 && more &&
            normal_match_look(top, normal_point_compare(p, kept) < 0 ? p : kept, true, start, &end, stop))
        {
            return true;
        }
        *index = *index < 0 ? count - 1 : *index;
    }
    else
    {
        if (more && low == 0 && normal_match_look((Point){p.x + 1, p.y}, kept, false, start, &end, stop))
        {
            return true;
        }
        if (low == count && more && normal_match_look(top, kept, false, start, &end, stop))
        {
            return true;
        }
        *index = low < count ? low : count ? 0 : -1;
    }
    if (*index >= 0)
    {
        *start = normal_state.matches[*index].start;
        return true;
    }
    return more && normal_match_look(top, kept, true, start, &end, stop);
}

static bool normal_go_match(Point from, bool backward)
{
    Point start;
    if (!normal_match_from(from, backward, &start, &normal_state.cur_match))
    {
        return false;
    }
    normal_state.cur = start;
    normal_clamp(&normal_state.cur); // (the history may have lost rows since the search)
    normal_center_cursor();
    normal_pane->redraw = true;
    return true;
}

// what is typed after / was looked for: on its first match from where / began
static void normal_search_show(void)
{
    normal_state.cur = normal_state.saved;
    normal_clamp(&normal_state.cur);
    if (!normal_go_match(normal_state.saved, normal_state.search_back))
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

static void normal_on_search_changed(void *context, const char *text)
{
    (void)context;
    if (!normal_begin())
    {
        return;
    }
    normal_search_begin(text, text && normal_has_capital(text));
    if (!normal_searching.on || normal_search_continue(time_now_ms() + SEARCH_SLICE_MS))
    {
        normal_search_show();
    }
}

static f64 normal_search_tick(void)
{
    if (!normal_searching.on || !normal_begin())
    {
        return 0;
    }
    f64 now = time_now_ms();
    if (!normal_search_continue(now + SEARCH_SLICE_MS))
    {
        return now;
    }
    normal_search_show();
    return 0;
}

static void normal_on_search_done(void *context, s32 idx, const char *text, const char *key)
{
    (void)context, (void)idx, (void)key;
    normal_state.search_typing = false;
    normal_search_any_case = text && *text ? false : normal_search_any_case;
    if (!normal_begin())
    {
        return;
    }
    if (text && normal_searching.on && normal_search_continue(INFINITY))
    {
        normal_search_show();
    }
    if (!text)
    { // cancelled: back where it started
        normal_search_begin(NULL, false);
        normal_state.cur = normal_state.saved;
        normal_clamp(&normal_state.cur);
        normal_scroll_to(normal_state.saved_off);
        normal_show_cursor();
    }
    else if (*text && !normal_has_matches())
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
    normal_search_any_case = true; // (* and #: Neovim's ignore 'smartcase' too)
    picker_history_note("search", word);
    normal_search_begin(word, false);
    if (normal_searching.on)
    {
        normal_search_continue(INFINITY);
    }
    normal_go_match(normal_state.cur, backward);
}

static bool normal_search_again(void)
{
    const char *last = picker_history_last("search");
    if (!last)
    {
        notify(true, "no search yet: / or ?");
        return false;
    }
    normal_search_close(); // (the text is read anew: more may have come since)
    normal_search_begin(last, !normal_search_any_case && normal_has_capital(last));
    if (normal_searching.on)
    {
        normal_search_continue(INFINITY);
    }
    if (!normal_has_matches())
    {
        notify(true, "not found: %s", last);
        return false;
    }
    return true;
}

static void normal_search_hide(void)
{
    if (!normal_begin())
    {
        return;
    }
    normal_matches_clear();
    normal_pane->dirty = normal_pane->redraw = true;
    app.bar_dirty = true; // (the match's number)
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
