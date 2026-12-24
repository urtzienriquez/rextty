// NORMAL mode's state and the text it moves through: reading a pane's rows, the view that holds still, and the
// selection.

enum
{
    V_NONE,
    V_CHAR,
    V_LINE,
    V_BLOCK
};

// what an operator does to the text a motion or an object covers (y, d, c, g~, gu, gU)
enum
{
    OP_NONE,
    OP_YANK,
    OP_DELETE,
    OP_CHANGE,
    OP_SWAP_CASE,
    OP_LOWER,
    OP_UPPER
};
static const char *const normal_op_keys[] = {"", "y", "d", "c", "g~", "gu", "gU"}; // (as the bar shows them)

typedef struct
{
    Point start, end; // (the cells)
} Match;

static struct
{
    bool on;
    u64 gen; // the pane
    Point cur, anchor;
    Point entered; // where NORMAL mode put the cursor when it began (elsewhere: you moved it)
    s32 want_x;    // the column j and k keep (INT_MAX: the end of the line)
    s32 vmode;
    bool by_wheel;      // entered by scrolling back: leaves at the bottom again
    bool follow;        // the cursor sits on the program's (until it moves)
    bool follow_output; // and the view follows the output too, until a key moves the cursor (the program cleared
                        // the text the cursor was on: normal_on_output)
    bool follow_bottom; // G: the cursor stays on the last line and the view at the bottom as output comes, until a
                        // key moves the cursor (other panes, tabs and sessions in between don't: Pane.normal_bottom)
    f64 answer_until;   // the program was given a key that may move its cursor (alt+h/j/k/l in Neovim): if it does by
                        // then, the cursor goes with it (0: no such key, or it was answered, or a key came since)
    // keys
    Key seq[NORMAL_MAX_KEYS];
    s32 sequence_count;
    s32 count;
    s32 op; // an operator waiting for a motion or an object (OP_NONE: none)
    s32 op_count;
    s32 wait_char;                  // a command waiting for its character (-1: none)
    Key wait_keys[NORMAL_MAX_KEYS]; // the keys of the binding that waits (the clue box shows them)
    s32 wait_key_count;
    s32 last_find;
    u32 last_find_ch;
    // search
    GhosttySearch search;
    bool search_back;
    Arena *match_arena; // the matches, first to last
    Match *matches;
    s32 match_count;
    bool match_more; // there are more than are kept (SEARCH_MATCHES_MAX)
    s32 cur_match;   // the one we're on (-1)
    bool search_typing;
    Point saved; // where / started
    u64 saved_off;
    // the text yanked last, lit until yank_until (0: not lit), as Neovim's vim.hl.on_yank
    Point yank_start, yank_end;
    s32 yank_mode;
    bool yank_to_end; // a block that went to each line's end ($)
    f64 yank_until;
    u64 yank_gen; // the pane it was in
    // the last yank, which p and P put in the shell's command line (deleting leaves it, and the clipboard, alone)
    Buffer register_text;
    bool register_lines;
} normal_state = {.wait_char = -1, .cur_match = -1};

// the pane and its terminal, for this key or frame
static Pane *normal_pane;
static GhosttyTerminal normal_term;
static s32 normal_width, normal_rows;

static u64 view_off, view_len;

#define MAX_ROW_CELLS 2048
static struct
{ // (read again when its pane has had output since, or has other rows)
    s32 y;
    u64 pane_gen, output_count;
    s32 rows, width;
    bool valid, wrap;
    s32 sem;
    u32 cp[MAX_ROW_CELLS];
    bool tail[MAX_ROW_CELLS];  // the second half of a wide character
    bool more[MAX_ROW_CELLS];  // more codepoints than cp in the cell (an accent of its own, a joined emoji)
    bool input[MAX_ROW_CELLS]; // typed at a shell's prompt (OSC 133 marks it)
    bool starts_prompt;        // the row begins with a prompt's own text
} normal_row_text;

// the text read next is this pane's (it has a terminal)
static void normal_read_pane(Pane *pane)
{
    normal_pane = pane;
    normal_term = pane->term;
    u16 cols = 0;
    ghostty_terminal_get(normal_term, GHOSTTY_TERMINAL_DATA_COLS, &cols);
    normal_width = MAX(cols, 1);
    GhosttyTerminalScrollbar sb = {0};
    ghostty_terminal_get(normal_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &sb);
    normal_rows = (s32)MAX(sb.total, 1);
    view_off = sb.offset;
    view_len = MAX(sb.len, 1);
}

static bool normal_begin(void)
{
    Pane *pane = normal_state.on ? app_pane_by_gen(normal_state.gen) : NULL;
    if (!pane || !pane->term)
    {
        return false;
    }
    normal_read_pane(pane);
    return true;
}

static bool normal_active(void)
{
    return normal_state.on;
}

// ---------------------------------------------------------------------------
// reading the text

static bool normal_grid_ref(s32 x, s32 y, GhosttyGridRef *ref)
{
    GhosttyPoint pt = {.tag = GHOSTTY_POINT_TAG_SCREEN, .value = {.coordinate = {.x = (u16)x, .y = (u32)y}}};
    *ref = (GhosttyGridRef){0};
    return ghostty_terminal_grid_ref(normal_term, pt, ref) == GHOSTTY_SUCCESS;
}

// what the shell's marks (OSC 133) make of a row: one flag, without reading its cells
static GhosttyRowSemanticPrompt normal_row_semantic(s32 y)
{
    GhosttyRowSemanticPrompt semantic = GHOSTTY_ROW_SEMANTIC_NONE;
    GhosttyGridRef ref;
    GhosttyRow row;
    if (normal_grid_ref(0, y, &ref) && ghostty_grid_ref_row(&ref, &row) == GHOSTTY_SUCCESS)
    {
        ghostty_row_get(row, GHOSTTY_ROW_DATA_SEMANTIC_PROMPT, &semantic);
    }
    return semantic;
}

static bool normal_load_row(s32 y)
{
    if (normal_row_text.valid && normal_row_text.y == y && normal_row_text.pane_gen == normal_pane->gen &&
        normal_row_text.output_count == normal_pane->output_count && normal_row_text.rows == normal_rows &&
        normal_row_text.width == normal_width)
    {
        return true;
    }
    normal_row_text.valid = false;
    if (y < 0 || y >= normal_rows)
    {
        return false;
    }
    GhosttyGridRef ref;
    if (!normal_grid_ref(0, y, &ref))
    {
        return false;
    }
    GhosttyRow row;
    normal_row_text.wrap = false;
    normal_row_text.sem = (s32)normal_row_semantic(y);
    if (ghostty_grid_ref_row(&ref, &row) == GHOSTTY_SUCCESS)
    {
        ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &normal_row_text.wrap);
    }
    for (s32 x = 0; x < normal_width && x < MAX_ROW_CELLS; x++)
    {
        ref.x = (u16)x; // (the same row: one lookup for all of it)
        GhosttyCell cell;
        u32 cp = 0;
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        GhosttyCellSemanticContent content = GHOSTTY_CELL_SEMANTIC_OUTPUT;
        GhosttyCellContentTag tag = GHOSTTY_CELL_CONTENT_CODEPOINT;
        if (ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
        {
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &content);
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CONTENT_TAG, &tag);
        }
        normal_row_text.cp[x] = cp == 0x7f ? 0 : cp; // (a DEL that was printed: typed back, it would erase)
        normal_row_text.tail[x] = wide == GHOSTTY_CELL_WIDE_SPACER_TAIL;
        normal_row_text.more[x] = tag == GHOSTTY_CELL_CONTENT_CODEPOINT_GRAPHEME;
        normal_row_text.input[x] = content == GHOSTTY_CELL_SEMANTIC_INPUT;
        if (x == 0)
        {
            normal_row_text.starts_prompt = content == GHOSTTY_CELL_SEMANTIC_PROMPT;
        }
    }
    normal_row_text.y = y;
    normal_row_text.pane_gen = normal_pane->gen, normal_row_text.output_count = normal_pane->output_count;
    normal_row_text.rows = normal_rows, normal_row_text.width = normal_width;
    normal_row_text.valid = true;
    return true;
}

static u32 normal_codepoint_at(Point p)
{
    if (p.x < 0 || p.x >= MIN(normal_width, MAX_ROW_CELLS) || !normal_load_row(p.y))
    {
        return 0;
    }
    if (normal_row_text.tail[p.x] && p.x > 0)
    {
        return normal_row_text.cp[p.x - 1];
    }
    return normal_row_text.cp[p.x];
}

static bool normal_is_blank(u32 c)
{
    return c == 0 || c == ' ' || c == '\t';
}

// 0 a space, 1 a word character, 2 punctuation (big: everything not a space is 1)
static s32 normal_class(Point p, bool big)
{
    u32 c = normal_codepoint_at(p);
    if (normal_is_blank(c))
    {
        return 0;
    }
    if (big)
    {
        return 1;
    }
    return c >= 0x80 || isalnum((s32)c) || c == '_' ? 1 : 2;
}

static s32 normal_line_end(s32 y)
{ // the last column with text (0 if none)
    if (!normal_load_row(y))
    {
        return 0;
    }
    for (s32 x = MIN(normal_width, MAX_ROW_CELLS) - 1; x > 0; x--)
    {
        if (!normal_is_blank(normal_row_text.cp[x]) && !normal_row_text.tail[x])
        {
            return x;
        }
    }
    return 0;
}

static s32 normal_first_char(s32 y)
{
    if (!normal_load_row(y))
    {
        return 0;
    }
    for (s32 x = 0; x < MIN(normal_width, MAX_ROW_CELLS); x++)
    {
        if (!normal_is_blank(normal_row_text.cp[x]))
        {
            return x;
        }
    }
    return 0;
}

static bool normal_empty_row(s32 y)
{
    return normal_load_row(y) && normal_first_char(y) == 0 && normal_is_blank(normal_row_text.cp[0]);
}

// the last line with something on it, in the screen at the bottom (G without a count)
static s32 normal_last_line(void)
{
    s32 y = normal_rows - 1;
    while (y > 0 && y > normal_rows - (s32)view_len - 1 && normal_empty_row(y))
    {
        y--;
    }
    return y;
}

// p is the second half of a wide character
static bool normal_is_tail(Point p)
{
    return p.x > 0 && p.x < MAX_ROW_CELLS && normal_load_row(p.y) && normal_row_text.tail[p.x];
}

static bool normal_step_forward(Point *p)
{ // one cell on (across rows); false at the very end
    if (p->x + 1 < normal_width)
    {
        p->x++;
        if (normal_is_tail(*p))
        {
            return normal_step_forward(p);
        }
        return true;
    }
    if (p->y + 1 >= normal_rows)
    {
        return false;
    }
    p->x = 0, p->y++;
    return true;
}

static bool normal_back(Point *p)
{
    if (p->x > 0)
    {
        p->x--;
        if (normal_is_tail(*p))
        {
            return normal_back(p);
        }
        return true;
    }
    if (p->y == 0)
    {
        return false;
    }
    p->y--, p->x = normal_width - 1;
    if (normal_is_tail(*p))
    {
        p->x--; // (a wide character's first half)
    }
    return true;
}

// ---------------------------------------------------------------------------
// the view and the selection

static void normal_scroll_to(u64 row)
{
    GhosttyTerminalScrollViewport s = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW};
    s.value.row = (u64)row;
    ghostty_terminal_scroll_viewport(normal_term, s);
    normal_pane->dirty = true;
    GhosttyTerminalScrollbar sb = {0};
    ghostty_terminal_get(normal_term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &sb);
    view_off = sb.offset, view_len = MAX(sb.len, 1);
}

static void normal_clamp(Point *p)
{
    p->y = MIN(MAX(p->y, 0), normal_rows - 1);
    p->x = MIN(MAX(p->x, 0), normal_width - 1);
    if (normal_is_tail(*p))
    {
        p->x--;
    }
}

static void normal_show_cursor(void)
{ // scroll so the cursor is on screen
    if ((u64)normal_state.cur.y < view_off)
    {
        normal_scroll_to((u64)normal_state.cur.y);
    }
    else if ((u64)normal_state.cur.y >= view_off + view_len)
    {
        normal_scroll_to((u64)normal_state.cur.y - view_len + 1);
    }
}

// zz: the cursor's line in the middle of the window, as far as the text goes
static void normal_center_cursor(void)
{
    normal_scroll_to((u64)MAX((s64)normal_state.cur.y - (s64)view_len / 2, 0));
    normal_pane->view_put = VIEWPORT_MIDDLE;
}

// after a jump: a place out of the view comes to its middle, as in Neovim; the view holds still for one that is in it
static void normal_show_jump(void)
{
    if ((u64)normal_state.cur.y < view_off || (u64)normal_state.cur.y >= view_off + view_len)
    {
        normal_center_cursor();
    }
}

static void normal_cursor_into_view(void)
{ // the other way: keep the cursor on screen
    if ((u64)normal_state.cur.y < view_off)
    {
        normal_state.cur.y = (s32)view_off;
    }
    if ((u64)normal_state.cur.y >= view_off + view_len)
    {
        normal_state.cur.y = (s32)(view_off + view_len - 1);
    }
    normal_clamp(&normal_state.cur);
}

// where the program's cursor is (normal_begin first)
static Point normal_program_cursor(void)
{
    u16 cx = 0, cy = 0, rows = 0;
    ghostty_terminal_get(normal_term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &cx);
    ghostty_terminal_get(normal_term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cy);
    ghostty_terminal_get(normal_term, GHOSTTY_TERMINAL_DATA_ROWS, &rows);
    return (Point){MIN(cx, normal_width - 1), normal_rows - rows + cy};
}

static void normal_cursor_to_program(void)
{
    normal_state.cur = normal_program_cursor();
    normal_state.want_x = normal_state.cur.x;
}

// on the last line with something on it, the view at the bottom (normal_begin first): where G puts it, again as
// output comes while it follows the bottom
static void normal_cursor_to_bottom(void)
{
    GhosttyTerminalScrollViewport bottom = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
    ghostty_terminal_scroll_viewport(normal_term, bottom);
    normal_begin(); // (view_off, view_len)
    normal_pane->dirty = true;
    s32 y = normal_last_line();
    normal_state.cur = (Point){normal_first_char(y), y};
    normal_state.want_x = normal_state.cur.x;
}

// A pane's terminal reflows (a new width): NORMAL mode's cursor, its selection's other end and the top of its view
// keep to their text, as Ghostty's selection does (libghostty's tracked references move with it). A view at the
// bottom stays there, and a cursor on the program's stays on it. The matches of a search are cells that moved: they
// go.
static struct
{
    GhosttyTrackedGridRef cursor, anchor, top; // (NULL: not tracked)
    bool at_bottom, cursor_follows;            // before the resize
    f64 at_bottom_at; // when it left the view at the bottom (0: never), so the program's redraw isn't held
} normal_reflow;

enum
{
    NORMAL_REDRAW_MS = 300 // (how long after a reflow output is the program's redraw for its new size)
};

static GhosttyTrackedGridRef normal_track_point(Point p)
{
    GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_SCREEN, .value = {.coordinate = {.x = (u16)p.x, .y = (u32)p.y}}};
    GhosttyTrackedGridRef ref = NULL;
    ghostty_terminal_grid_ref_track(normal_term, point, &ref);
    return ref; // (NULL: not found, and that point stays as it was)
}

// where a tracked point went, into *p (unchanged if it went nowhere); the reference is freed. False: not tracked, or
// its text went (erased with the scrollback, or the terminal was made again).
static bool normal_track_take(GhosttyTrackedGridRef *ref, Point *p)
{
    GhosttyPointCoordinate at;
    bool found = *ref && ghostty_tracked_grid_ref_point(*ref, GHOSTTY_POINT_TAG_SCREEN, &at) == GHOSTTY_SUCCESS;
    if (found)
    {
        *p = (Point){at.x, (s32)at.y};
    }
    ghostty_tracked_grid_ref_free(*ref); // (NULL: nothing)
    *ref = NULL;
    return found;
}

// what NORMAL mode tracks across a read of its pane's output (normal_on_output): (NULL: not tracked)
static struct
{
    GhosttyTrackedGridRef cursor, anchor, top;
    GhosttyTrackedGridRef history; // the scrollback's last row: how far the rows moved up when the oldest went, and
    s32 history_y;                 // whether the program cleared it
    bool held;                     // the view was at the bottom: it goes back to top
    Point cur;                     // where the cursor was
    Point program;                 // and the program's
    s32 rows;                      // the rows there were
    GhosttyTerminalScreen screen;  // the one shown: the points are its
} normal_hold;

static GhosttyTerminalScreen normal_screen(GhosttyTerminal term)
{
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    return screen;
}

static void normal_hold_drop(void)
{
    ghostty_tracked_grid_ref_free(normal_hold.cursor); // (NULL: nothing)
    ghostty_tracked_grid_ref_free(normal_hold.anchor);
    ghostty_tracked_grid_ref_free(normal_hold.top);
    ghostty_tracked_grid_ref_free(normal_hold.history);
    normal_hold.cursor = normal_hold.anchor = normal_hold.top = normal_hold.history = NULL;
}

// The scrollback's last row (NULL: there is none). It goes only when the program clears the scrollback, or when all of
// it was replaced: at the limit the oldest rows go, some hundreds at once.
static GhosttyTrackedGridRef normal_track_history(s32 *y)
{
    *y = normal_rows - (s32)view_len - 1;
    return *y >= 0 ? normal_track_point((Point){0, *y}) : NULL;
}

// rows came above the text, or went (rows < 0): what is kept by its row goes with it
static void normal_rows_moved(s32 rows)
{
    normal_state.saved.y = MAX(normal_state.saved.y + rows, 0);
    normal_state.saved_off = (u64)MAX((s64)normal_state.saved_off + rows, 0);
    normal_state.yank_start.y += rows, normal_state.yank_end.y += rows;
    s32 gone = 0;
    for (s32 i = 0; i < normal_state.match_count; i++)
    {
        normal_state.matches[i].start.y += rows, normal_state.matches[i].end.y += rows;
        gone += normal_state.matches[i].start.y < 0;
    }
    if (gone)
    { // (they are in order)
        normal_state.matches += gone;
        normal_state.match_count -= gone;
        normal_state.cur_match = MAX(normal_state.cur_match - gone, -1);
    }
}

static void normal_history_grew(Pane *pane, s32 rows)
{
    if (!normal_state.on || pane->gen != normal_state.gen)
    {
        return;
    }
    normal_state.cur.y += rows, normal_state.anchor.y += rows;
    normal_rows_moved(rows);
    app.bar_dirty = true; // (the bar's line and count)
}

static void normal_resize_begin(Pane *pane)
{
    normal_place_resize_begin(pane);
    if (!normal_state.on || pane->gen != normal_state.gen || !normal_begin())
    {
        return;
    }
    normal_hold_drop(); // (the reflow puts the points itself, and the view)
    // Only what needs it is tracked: a row with a tracked reference isn't trimmed in the reflow (a blank one stays).
    normal_reflow.at_bottom = view_off + view_len >= (u64)normal_rows;
    normal_reflow.cursor_follows = normal_state.follow && !normal_state.vmode && normal_reflow.at_bottom;
    if (!normal_reflow.cursor_follows && !normal_state.follow_bottom)
    {
        normal_reflow.cursor = normal_track_point(normal_state.cur);
    }
    if (normal_state.vmode)
    {
        normal_reflow.anchor = normal_track_point(normal_state.anchor);
    }
    if (!normal_reflow.at_bottom)
    {
        normal_reflow.top = normal_track_point((Point){0, (s32)view_off});
    }
}

static void normal_resize_end(Pane *pane)
{
    normal_place_resize_end(pane);
    Point top = {0, -1};
    normal_track_take(&normal_reflow.cursor, &normal_state.cur);
    normal_track_take(&normal_reflow.anchor, &normal_state.anchor);
    normal_track_take(&normal_reflow.top, &top);
    if (!normal_state.on || pane->gen != normal_state.gen || !normal_begin())
    {
        return;
    }
    normal_matches_clear();
    normal_row_text.valid = false; // (the rows were read at the old width)
    normal_reflow.at_bottom_at = normal_reflow.at_bottom ? time_now_ms() : 0;
    if (normal_reflow.at_bottom)
    {
        GhosttyTerminalScrollViewport bottom = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
        ghostty_terminal_scroll_viewport(normal_term, bottom);
        normal_begin(); // (view_off, view_len)
    }
    else if (top.y >= 0)
    {
        normal_scroll_to((u64)top.y);
    }
    if (normal_state.follow_bottom)
    {
        normal_cursor_to_bottom();
    }
    else if (normal_reflow.cursor_follows)
    {
        normal_cursor_to_program();
    }
    normal_clamp(&normal_state.cur);
    normal_clamp(&normal_state.anchor);
    normal_show_cursor();
    app.bar_dirty = true;
}

// A pane's text from row top at the top of its view, with NORMAL mode's cursor there when NORMAL mode is on the pane
// (help jumping to a tag)
static void normal_view_row(Pane *pane, s32 top, Point cursor)
{
    if (normal_state.on && pane->gen == normal_state.gen && normal_begin())
    {
        normal_state.cur = cursor;
        normal_clamp(&normal_state.cur);
        normal_state.want_x = normal_state.cur.x;
        normal_state.follow = normal_state.follow_bottom = false;
        normal_scroll_to((u64)MAX(top, 0));
        normal_cursor_into_view();
        app.bar_dirty = true;
        return;
    }
    GhosttyTerminalScrollViewport row = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW};
    row.value.row = (u64)MAX(top, 0);
    ghostty_terminal_scroll_viewport(pane->term, row);
    pane->dirty = true;
}

// the visual block goes to each line's own end: $ in it, and j or k after (Neovim's curswant at MAXCOL)
static bool normal_block_to_end(void)
{
    return normal_state.vmode == V_BLOCK && normal_state.want_x == INT_MAX;
}

// the last column of a row's text, -1 when it has none
static s32 normal_row_end(s32 y)
{
    return normal_empty_row(y) ? -1 : normal_line_end(y);
}

static bool normal_make_selection(Point a, Point b, s32 mode, GhosttySelection *sel)
{
    if (mode != V_BLOCK && normal_point_compare(a, b) > 0)
    {
        Point t = a;
        a = b, b = t;
    }
    if (mode == V_BLOCK && normal_block_to_end())
    { // (a rectangle to the longest line's end: what is past a shorter line's end is spaces, which the yank
      // trims and the drawing leaves unlit, normal_draw_block_ends)
        // (a is the anchor: the cursor's side is the end of the line, so the block starts at the anchor's column)
        s32 left = a.x, right = left, first = MIN(a.y, b.y), last = MAX(a.y, b.y);
        for (s32 y = first; y <= last; y++)
        {
            right = MAX(right, normal_row_end(y));
        }
        a = (Point){left, first}, b = (Point){right, last};
    }
    if (mode == V_LINE)
    {
        a.x = 0, b.x = normal_width - 1;
    }
    GhosttyGridRef ra, rb;
    if (!normal_grid_ref(a.x, a.y, &ra) || !normal_grid_ref(b.x, b.y, &rb))
    {
        return false;
    }
    *sel = (GhosttySelection){.start = ra, .end = rb, .rectangle = mode == V_BLOCK};
    return true;
}

static void normal_update_selection(void)
{
    GhosttySelection sel;
    if (normal_state.vmode && normal_make_selection(normal_state.anchor, normal_state.cur, normal_state.vmode, &sel))
    {
        ghostty_terminal_set(normal_term, GHOSTTY_TERMINAL_OPT_SELECTION, &sel);
    }
    else
    {
        ghostty_terminal_set(normal_term, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
    }
    normal_pane->dirty = true;
}

// a selection's text, plain, in the arena (NULL: none)
static char *normal_selection_text(Arena *arena, GhosttyTerminal t, const GhosttySelection *sel, u64 *len)
{
    GhosttyFormatter f;
    *len = 0;
    if (ghostty_formatter_terminal_new(NULL, &f, t) != GHOSTTY_SUCCESS)
    {
        return NULL;
    }
    GhosttyFormatterFormat emit = GHOSTTY_FORMATTER_FORMAT_PLAIN;
    bool yes = true;
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EMIT, &emit);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_UNWRAP, &yes);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_TRIM, &yes);
    ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_SELECTION, sel);
    u8 *buf = NULL;
    u64 n = 0;
    char *out = NULL;
    if (ghostty_formatter_format_alloc(f, NULL, &buf, &n) == GHOSTTY_SUCCESS && buf)
    {
        out = arena_push_text(arena, (const char *)buf, n);
        *len = n;
        ghostty_free(NULL, buf, n);
    }
    ghostty_formatter_free(f);
    return out;
}
