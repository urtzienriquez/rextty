// The part of its terminal a window shows. A program has one size, its largest window's (pane_size_wanted); a smaller
// window on it is a view of the same text with a size of its own, as Neovim's windows on a file: lines longer than the
// window wrap at its width ('wrap'), and the rows around the cursor are shown. The program and its terminal know
// nothing of it: Pane.view_rows says, for each row of the window, which cells of the terminal's view are there (none:
// the window has the terminal's size, and a cell is where it is). A full-screen program (the alternate screen) draws
// rows and not lines: it isn't wrapped but cut, the columns around the cursor shown.

enum
{
    BOX_DRAWING_FIRST = 0x2500,
    BOX_DRAWING_LAST = 0x257F
};

// one past the last column of a row with something to wrap for. Rules and the right side of a box aren't: they are as
// wide as the terminal, and would only leave a piece of themselves on a row of its own.
static s32 viewport_text_end(GhosttyGridRef ref, s32 columns)
{
    for (s32 x = columns - 1; x >= 0; x--)
    {
        ref.x = (u16)x;
        GhosttyCell cell;
        u32 codepoint = 0;
        if (ghostty_grid_ref_cell(&ref, &cell) != GHOSTTY_SUCCESS)
        {
            continue;
        }
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &codepoint);
        if (codepoint > ' ' && (codepoint < BOX_DRAWING_FIRST || codepoint > BOX_DRAWING_LAST))
        {
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
            return MIN(x + (wide == GHOSTTY_CELL_WIDE_WIDE ? 2 : 1), columns);
        }
    }
    return 0;
}

static bool viewport_ref(const Pane *p, s32 x, s32 y, GhosttyGridRef *ref)
{
    GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_VIEWPORT, .value = {.coordinate = {.x = (u16)x, .y = (u32)y}}};
    *ref = (GhosttyGridRef){0};
    return ghostty_terminal_grid_ref(p->term, point, ref) == GHOSTTY_SUCCESS;
}

static bool viewport_is_wide(const Pane *p, s32 cell_index, s32 columns)
{
    GhosttyGridRef ref;
    GhosttyCell cell;
    GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
    if (viewport_ref(p, cell_index % columns, cell_index / columns, &ref) &&
        ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS)
    {
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
    }
    return wide == GHOSTTY_CELL_WIDE_WIDE;
}

// the rows of the view, wrapped at the window's width; cursor (a cell of the view) is always on one
static void viewport_wrap(Pane *p, s32 columns, s32 rows, s32 cursor)
{
    for (s32 y = 0; y < rows; y++)
    {
        s32 at = y * columns; // (a line starts here: the rows the terminal wrapped it onto are one line again)
        while (y + 1 < rows && pane_row_wraps(p->term, GHOSTTY_POINT_TAG_VIEWPORT, y))
        {
            y++;
        }
        GhosttyGridRef ref;
        s32 last = (y + 1) * columns, end = y * columns;
        end += viewport_ref(p, 0, y, &ref) ? viewport_text_end(ref, columns) : 0;
        end = cursor >= at && cursor < last ? MAX(end, cursor + 1) : end;
        do
        {
            s32 count = MIN(p->w, last - at);
            if (count > 1 && at + count < last && viewport_is_wide(p, at + count - 1, columns))
            {
                count--; // (a wide character goes to the next row whole)
            }
            *arena_array_push(p->arena, p->view_rows, p->view_row_count, p->view_row_capacity) =
                (ViewportRow){at, count};
            at += count;
        } while (at < end);
        p->view_rows_used = end > y * columns ? p->view_row_count : p->view_rows_used;
    }
}

// the rows of the view cut at the window's width, the cursor's column among those shown
static void viewport_cut(Pane *p, s32 columns, s32 rows, s32 cursor_x)
{
    s32 left = MIN(MAX(p->columns_left, cursor_x - p->w + 1), cursor_x);
    p->columns_left = MAX(MIN(left, columns - p->w), 0);
    for (s32 y = 0; y < rows; y++)
    {
        *arena_array_push(p->arena, p->view_rows, p->view_row_count, p->view_row_capacity) =
            (ViewportRow){y * columns + p->columns_left, MIN(p->w, columns)};
    }
    p->view_rows_used = rows;
}

static void viewport_update(Pane *p)
{
    bool is_cut = p->rows_cut > 0 || p->columns_cut > 0;
    if (!p->term || p->w <= 0 || p->h <= 0 || (!is_cut && !p->view_row_count))
    {
        return;
    }
    GhosttyTerminalScrollbar rows = {0};
    u16 columns = 0, screen_rows = 0, program_x = 0, program_y = 0;
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &rows);
    ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_COLS, &columns);
    ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_ROWS, &screen_rows);
    ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &program_x);
    ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &program_y);
    ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    s32 row_count = (s32)rows.len;
    // the cursor kept in view: NORMAL mode's, or the program's
    s32 bottom_y = (s32)(rows.total - rows.offset) - screen_rows + program_y;
    s32 x = 0, y = 0;
    if (!normal_point_in_view(p, &x, &y))
    {
        x = program_x, y = bottom_y;
    }
    x = MIN(x, MAX(columns - 1, 0));
    bool cursor_in_view = y >= 0 && y < row_count, on_program = x == program_x && y == bottom_y;
    ViewportKey key = {p->w, p->h, columns, row_count, rows.offset, cursor_in_view ? y * columns + x : -1};
    if (!is_cut || p->dirty || p->view_put || memcmp(&key, &p->view_key, sizeof key) != 0)
    {
        p->view_key = key;
        ArenaTemp scratch = scratch_begin(NULL);
        s32 count_was = p->view_row_count, above_was = p->rows_above, above = p->rows_above;
        ViewportRow *was = arena_push_array(scratch.arena, ViewportRow, (u64)count_was + 1);
        if (count_was)
        {
            memcpy(was, p->view_rows, sizeof *was * (u64)count_was);
        }
        p->view_row_count = p->view_rows_used = 0, p->view_columns = columns;
        if (is_cut && screen == GHOSTTY_TERMINAL_SCREEN_PRIMARY)
        {
            viewport_wrap(p, columns, row_count, key.cursor);
        }
        else if (is_cut)
        {
            viewport_cut(p, columns, row_count, x);
        }
        p->rows_above = 0;
        s32 row = 0, column = x;
        if (cursor_in_view)
        {
            row = y;
            viewport_place(p, &column, &row);
        }
        if (cursor_in_view && p->view_put)
        {
            above = p->view_put == VIEWPORT_TOP ? row : row - (p->view_put == VIEWPORT_MIDDLE ? p->h / 2 : p->h - 1);
        }
        else if (cursor_in_view && on_program && screen == GHOSTTY_TERMINAL_SCREEN_PRIMARY)
        { // (what the program has under its cursor too, where it fits)
            above = MIN(p->view_rows_used - p->h, row);
        }
        else if (cursor_in_view)
        {
            above = MIN(MAX(above, row - p->h + 1), row);
        }
        else
        { // (scrolled back from it: it stays where it was, and reaches the first row)
            above = (s32)MIN((u64)above, rows.offset);
        }
        p->rows_above = MAX(MIN(above, p->view_row_count - p->h), 0);
        if (p->rows_above != above_was || p->view_row_count != count_was ||
            memcmp(was, p->view_rows, sizeof *was * (u64)count_was) != 0)
        {
            p->dirty = p->redraw = true;
            p->imgs_read = false; // (their places are the window's)
        }
        scratch_end(scratch);
    }
    p->view_put = VIEWPORT_KEEP;
}

static void viewport_place(const Pane *p, s32 *x, s32 *y)
{
    if (!p->view_row_count || *y < 0)
    {
        *y -= p->rows_above;
        return;
    }
    s32 cell = *y * p->view_columns + *x, low = 0, high = p->view_row_count - 1;
    while (low < high)
    { // (the last row that starts at the cell or before it)
        s32 middle = (low + high + 1) / 2;
        if (p->view_rows[middle].start <= cell)
        {
            low = middle;
        }
        else
        {
            high = middle - 1;
        }
    }
    *x = cell - p->view_rows[low].start, *y = low - p->rows_above;
}

static bool viewport_to_window(const Pane *p, s32 *x, s32 *y)
{
    viewport_place(p, x, y);
    return *x >= 0 && *x < p->w && *y >= 0 && *y < p->h;
}

static void viewport_from_window(const Pane *p, s32 *x, s32 *y)
{
    if (!p->view_row_count)
    {
        return;
    }
    const ViewportRow *row = &p->view_rows[MAX(MIN(*y + p->rows_above, p->view_row_count - 1), 0)];
    s32 cell = row->start + MAX(MIN(*x, row->count - 1), 0);
    *x = cell % p->view_columns, *y = cell / p->view_columns;
}

static void viewport_visible(const Pane *p, s32 *first, s32 *last)
{
    s32 left = 0, right = MAX(p->w - 1, 0);
    *first = 0, *last = MAX(p->h - 1, 0);
    viewport_from_window(p, &left, first);
    viewport_from_window(p, &right, last);
}
