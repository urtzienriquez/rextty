// A window's place in its text (Pane.normal_*), as a Neovim window's: its cursor and view while another has the focus,
// the copy a split starts from, and finding the cursor's text again when a resize makes the program draw itself anew.

static void normal_place_drop(Pane *pane)
{
    ghostty_tracked_grid_ref_free(pane->normal_cursor); // (NULL: nothing)
    ghostty_tracked_grid_ref_free(pane->normal_history);
    pane->normal_cursor = pane->normal_history = NULL;
    pane->normal_kept = false;
}

// the rows a pane has as its place is kept (normal_read_pane first)
static void normal_place_note_rows(Pane *pane)
{
    s32 y;
    ghostty_tracked_grid_ref_free(pane->normal_history);
    pane->normal_rows = normal_rows;
    pane->normal_screen = normal_screen(pane->term);
    pane->normal_history = normal_track_history(&y);
}

static bool normal_place_is_lost(const Pane *pane, u64 rows)
{
    GhosttyPointCoordinate at;
    return normal_screen(pane->term) != pane->normal_screen ||
           (rows < (u64)pane->normal_rows &&
            !(pane->normal_history &&
              ghostty_tracked_grid_ref_point(pane->normal_history, GHOSTTY_POINT_TAG_SCREEN, &at) == GHOSTTY_SUCCESS));
}

// NORMAL mode leaves its pane for another (normal_begin first): its cursor is kept on its text
static void normal_place_keep(void)
{
    Pane *pane = normal_pane;
    normal_place_drop(pane);
    pane->normal_kept = true;
    pane->normal_follow = normal_state.follow;
    pane->normal_bottom = normal_state.follow_bottom;
    pane->normal_want_x = normal_state.want_x;
    normal_place_note_rows(pane);
    if (!normal_state.follow && !normal_state.follow_bottom)
    {
        pane->normal_cursor = normal_track_point(normal_state.cur); // (NULL: not there, and it goes on the program's)
    }
}

// ---------------------------------------------------------------------------
// the cursor's text, across a resize

// A program that draws itself again for its new size (Claude Code clears the screen and the scrollback, and prints the
// conversation) takes away the text the cursor was on, and puts the same words back on other rows. So they are
// remembered before a resize, without the blanks (lines wrap elsewhere), and looked for in what comes after.
enum
{
    PLACE_FIND_MS = 1500,  // how long after a resize the program may take to draw itself again
    PLACE_MAX_ROWS = 5000, // how far above the end the cursor is still remembered (a ms or so to read)
    PLACE_ROOM_ROWS = 200, // looked through above where it should be
    PLACE_MIN_MATCH = 8    // fewer characters in common aren't the same text
};

// the characters from a point on, blanks left out: at most capacity of them in text; how many there are in all
static s32 normal_place_read(Point from, u32 *text, Point *points, s32 capacity, bool all)
{
    s32 count = 0;
    for (Point at = from; at.y < normal_rows && normal_load_row(at.y) && (all || count < capacity); at.y++, at.x = 0)
    {
        for (; at.x < MIN(normal_width, MAX_ROW_CELLS); at.x++)
        {
            u32 codepoint = normal_row_text.cp[at.x];
            if (normal_is_blank(codepoint))
            {
                continue;
            }
            if (count < capacity)
            {
                text[count] = codepoint;
                if (points)
                {
                    points[count] = at;
                }
            }
            count++;
        }
    }
    return count;
}

// where the window's cursor is, when it has one of its own (not on the program's); normal_read_pane first
static bool normal_place_cursor(const Pane *pane, Point *at)
{
    if (normal_state.on && pane->gen == normal_state.gen)
    {
        *at = normal_state.cur;
        return !normal_state.follow && !normal_state.follow_bottom && !normal_state.vmode;
    }
    GhosttyPointCoordinate point;
    if (!pane->normal_kept || !pane->normal_cursor ||
        ghostty_tracked_grid_ref_point(pane->normal_cursor, GHOSTTY_POINT_TAG_SCREEN, &point) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    *at = (Point){point.x, (s32)point.y};
    return true;
}

// the text around a point, into place (all: from_end too, which reads to the end)
static void normal_place_around(PlaceText *place, Point at, bool all)
{
    while (at.x > 0 && normal_is_blank(normal_codepoint_at(at)))
    {
        at.x--; // (past the end of a line: its last character)
    }
    place->from_end = normal_place_read(at, place->text, NULL, PLACE_AFTER, all);
    place->count = MIN(place->from_end, PLACE_AFTER);
    place->before_count = 0;
    for (; at.y >= 0 && place->before_count < PLACE_BEFORE; at.y--, at.x = normal_width)
    {
        while (--at.x >= 0 && place->before_count < PLACE_BEFORE)
        {
            u32 codepoint = normal_codepoint_at(at);
            if (!normal_is_blank(codepoint) && !normal_row_text.tail[at.x])
            {
                place->before[place->before_count++] = codepoint;
            }
        }
    }
}

static void normal_place_remember(Pane *pane, Point at)
{
    PlaceText *place = &pane->normal_text;
    place->count = 0, place->found = false;
    if (at.y < normal_rows - PLACE_MAX_ROWS)
    {
        return;
    }
    place->x = at.x, place->y = at.y;
    place->rows_below = normal_rows - at.y, place->width = normal_width;
    place->view_row = at.y - (s32)view_off;
    place->at_bottom = view_off + view_len >= (u64)normal_rows;
    normal_place_around(place, at, true);
}

// how many characters around text[i] are those around the cursor (0: not the cursor's own)
static s32 normal_place_match(const PlaceText *place, const u32 *text, s32 count, s32 i)
{
    s32 after = 0, before = 0;
    while (after < place->count && i + after < count && text[i + after] == place->text[after])
    {
        after++;
    }
    while (after && before < place->before_count && i - before > 0 && text[i - before - 1] == place->before[before])
    {
        before++;
    }
    return after + before;
}

static void normal_place_resize_begin(Pane *pane)
{
    f64 now = time_now_ms();
    normal_read_pane(pane);
    Point at;
    if (now >= pane->normal_text.until)
    { // (else a border is being dragged: the text from before the first resize)
        pane->normal_text.count = 0;
        if (normal_place_cursor(pane, &at))
        {
            normal_place_remember(pane, at);
        }
    }
    pane->normal_text.until = pane->normal_text.count ? now + PLACE_FIND_MS : 0;
}

// a cursor kept in a window that got smaller stays in its view, as Neovim's
static void normal_place_resize_end(Pane *pane)
{
    normal_read_pane(pane);
    const PlaceText *place = &pane->normal_text;
    Point at;
    if ((normal_state.on && pane->gen == normal_state.gen) || !place->count || place->view_row < 0 ||
        !normal_place_cursor(pane, &at))
    {
        return;
    }
    if ((u64)at.y < view_off)
    {
        normal_scroll_to((u64)at.y);
    }
    else if ((u64)at.y >= view_off + view_len)
    {
        normal_scroll_to((u64)at.y - view_len + 1);
    }
}

// before the pane's output: a cursor that a key moved since the resize is on other text now
static void normal_place_before_output(Pane *pane)
{
    PlaceText *place = &pane->normal_text;
    Point at;
    if (!place->until || !pane->term)
    {
        return;
    }
    if (time_now_ms() >= place->until)
    {
        place->until = 0, place->count = 0;
        return;
    }
    normal_read_pane(pane);
    if (normal_place_cursor(pane, &at) && (at.x != place->x || at.y != place->y))
    {
        normal_place_remember(pane, at);
    }
}

// after it: its text is looked for before the next frame
static void normal_place_after_output(Pane *pane)
{
    PlaceText *place = &pane->normal_text;
    Point at;
    if (!place->until || !place->count || !pane->term)
    {
        return;
    }
    place->due = true;
    normal_read_pane(pane);
    if (normal_place_cursor(pane, &at))
    { // (where the output left the cursor isn't a move of the user's)
        place->x = at.x, place->y = at.y;
    }
}

// the cursor is back on its text, and at the height in the window it was
static void normal_place_find(Pane *pane)
{
    PlaceText *place = &pane->normal_text;
    place->due = false;
    normal_place_before_output(pane); // (a key since then moved it)
    if (!place->until || !place->count || !pane->term)
    {
        return;
    }
    normal_read_pane(pane);
    s32 enough = MIN(PLACE_MIN_MATCH, place->count + place->before_count);
    Point at;
    if (normal_place_cursor(pane, &at) && !place->found)
    {
        PlaceText there = {0};
        normal_place_around(&there, at, false);
        if (there.count == place->count && there.before_count == place->before_count &&
            !memcmp(there.text, place->text, (u64)there.count * sizeof there.text[0]) &&
            !memcmp(there.before, place->before, (u64)there.before_count * sizeof there.before[0]))
        {
            return; // (it is still on it: libghostty's reflow kept it)
        }
    }
    ArenaTemp scratch = scratch_begin(NULL);
    // (as far from the end as it was, in lines that wrap more often, and some room for what the program adds)
    s32 below = place->rows_below * (1 + place->width / normal_width) + PLACE_ROOM_ROWS;
    s32 first = MAX(normal_rows - below, 0), capacity = (normal_rows - first) * normal_width;
    u32 *text = arena_push_array(scratch.arena, u32, capacity);
    Point *points = arena_push_array(scratch.arena, Point, capacity);
    s32 count = normal_place_read((Point){0, first}, text, points, capacity, false);
    s32 best = -1, best_same = enough - 1, best_distance = 0;
    for (s32 i = 0; i < count; i++)
    {
        s32 same = normal_place_match(place, text, count, i), distance = abs(count - i - place->from_end);
        if (same > best_same || (best >= 0 && same == best_same && distance < best_distance))
        {
            best = i, best_same = same, best_distance = distance;
        }
    }
    at = best >= 0 ? points[best] : (Point){0};
    scratch_end(scratch);
    if (best < 0)
    { // (not drawn yet, or gone)
        return;
    }
    place->found = true; // (what is drawn below it can still move the view)
    place->x = at.x, place->y = at.y;
    if (normal_state.on && pane->gen == normal_state.gen)
    {
        normal_state.cur = at;
        normal_state.want_x = at.x;
        normal_state.follow = normal_state.follow_output = normal_state.follow_bottom = false;
        app.bar_dirty = true;
    }
    else
    {
        normal_place_drop(pane);
        pane->normal_kept = true;
        pane->normal_follow = pane->normal_bottom = false;
        pane->normal_want_x = at.x;
        normal_place_note_rows(pane);
        pane->normal_cursor = normal_track_point(at);
    }
    if (place->view_row >= 0)
    {
        s32 bottom = normal_rows - (s32)view_len;
        bool at_bottom = place->at_bottom && at.y >= bottom;
        normal_scroll_to((u64)(at_bottom ? bottom : MAX(at.y - MIN(place->view_row, (s32)view_len - 1), 0)));
    }
}

// once a frame, not once a read: it reads thousands of rows, and a program's redraw comes in many pieces
static void normal_place_before_frame(void)
{
    for (s32 i = 0; i < app.pane_count; i++)
    {
        if (app.panes[i]->normal_text.due)
        {
            normal_place_find(app.panes[i]);
        }
    }
}

// ---------------------------------------------------------------------------

// A second window on a buffer starts where the first one is, as Neovim's :split: the same cursor and the same rows in
// view. (Rows are counted from the end: the history of one can be shorter.)
static void normal_place_copy(Pane *to, const Pane *from)
{
    if (!to->term || !from->term)
    {
        return;
    }
    bool on = normal_state.on && from->gen == normal_state.gen;
    GhosttyTerminalScrollbar rows = {0};
    ghostty_terminal_get(from->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &rows);
    Point at;
    bool has_cursor = normal_place_cursor(from, &at);
    normal_place_drop(to);
    to->normal_kept = on || from->normal_kept;
    to->normal_follow = on ? normal_state.follow : from->normal_follow;
    to->normal_bottom = on ? normal_state.follow_bottom : from->normal_bottom;
    to->normal_want_x = on ? normal_state.want_x : from->normal_want_x;
    to->normal_text = from->normal_text;
    normal_read_pane(to);
    s32 below = normal_rows - (s32)MAX(rows.total, 1);
    normal_place_note_rows(to);
    to->normal_text.y += below;
    if (has_cursor || (on && normal_state.vmode))
    {
        to->normal_cursor = normal_track_point((Point){at.x, MAX(at.y + below, 0)});
    }
    normal_scroll_to((u64)MAX((s32)rows.offset + below, 0));
}

// NORMAL mode comes back to a pane it left (normal_begin first): its cursor on the text it was kept on, while that
// text is in the view or the view is in the scrollback (then the view's nearest row). Else (the view at the bottom
// has moved past it, or its text went: normal_on_output) on the program's cursor, as when NORMAL mode starts. False:
// nothing kept.
static bool normal_place_restore(void)
{
    Pane *pane = normal_pane;
    if (!pane->normal_kept)
    {
        return false;
    }
    if (pane->normal_bottom)
    { // (G: still at the bottom, with what came meanwhile)
        normal_place_drop(pane);
        normal_state.follow = normal_state.follow_output = false;
        normal_state.follow_bottom = true;
        normal_cursor_to_bottom();
        return true;
    }
    Point at = {0};
    bool lost = normal_place_is_lost(pane, (u64)normal_rows);
    bool tracked = !pane->normal_follow && normal_track_take(&pane->normal_cursor, &at) && !lost;
    s32 want_x = pane->normal_want_x;
    normal_place_drop(pane);
    bool at_bottom = view_off + view_len >= (u64)normal_rows;
    bool in_view = tracked && (u64)at.y >= view_off && (u64)at.y < view_off + view_len;
    if (tracked && (in_view || !at_bottom))
    {
        normal_state.cur = at;
        normal_state.want_x = want_x;
        normal_state.follow = false;
        normal_cursor_into_view();
        return true;
    }
    normal_cursor_to_program();
    normal_state.follow = true;
    normal_state.follow_output = false;
    normal_cursor_into_view();
    return true;
}

// where a pane's kept cursor is in its view (false: nothing kept, it is on the program's, or not in the view)
static bool normal_place_in_view(Pane *pane, s32 *x, s32 *y)
{
    if (pane->normal_kept && pane->normal_bottom && pane->term)
    { // (G: on the last line, wherever output has put it; normal_place_restore goes there too)
        normal_read_pane(pane);
        s32 last = normal_last_line();
        *x = normal_first_char(last), *y = last - (s32)view_off;
        return *y >= 0 && *y < (s32)view_len;
    }
    GhosttyPointCoordinate at;
    if (!pane->normal_kept || !pane->normal_cursor || normal_screen(pane->term) != pane->normal_screen ||
        ghostty_tracked_grid_ref_point(pane->normal_cursor, GHOSTTY_POINT_TAG_VIEWPORT, &at) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    *x = at.x, *y = (s32)at.y;
    return true;
}
