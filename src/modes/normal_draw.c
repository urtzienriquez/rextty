// Drawing NORMAL mode over a pane: the cursor, the selection, the search's matches and the status.

// where a cell of the pane's text is on the screen (NULL: not shown)
static ScreenCell *normal_screen_cell(const Pane *pane, s32 x, s32 y)
{
    y -= (s32)view_off;
    bool shown = viewport_to_window(pane, &x, &y);
    x += pane->x, y += pane->y;
    return shown && x >= 0 && y >= 0 && x < app.scr.cols && y < app.scr.rows
               ? &app.scr.cur[(u64)y * (u64)app.scr.cols + (u64)x]
               : NULL;
}

// one cell of the pane's text (its row in the text, not on screen) on this background, over the program's (and in
// the bar's background colour, for text on a bright one)
static void normal_paint_cell(const Pane *pane, s32 x, s32 y, u32 bg, bool dark_text)
{
    ScreenCell *c = normal_screen_cell(pane, x, y);
    if (!c)
    {
        return;
    }
    c->bg = bg;
    if (dark_text)
    {
        c->fg = app.opt.c_tab_bg;
    }
    c->attrs &= (u16) ~(GHOSTTY_STYLE_FLAG_INVERSE | SCELL_SELECTED);
}

// the text yanked last, lit as the search's current match is (Neovim lights it as IncSearch)
static void normal_draw_yank(Pane *pane, s32 top, s32 bottom)
{
    Point a = normal_state.yank_start, b = normal_state.yank_end;
    s32 left = normal_state.yank_to_end ? a.x : MIN(a.x, b.x), right = MAX(a.x, b.x); // (a: the anchor)
    for (s32 y = MAX(MIN(a.y, b.y), top); y <= MIN(MAX(a.y, b.y), bottom - 1); y++)
    {
        s32 x0 = 0, x1 = normal_width - 1;
        if (normal_state.yank_mode == V_BLOCK)
        {
            x0 = left, x1 = normal_state.yank_to_end ? normal_row_end(y) : right;
        }
        else if (normal_state.yank_mode == V_CHAR)
        {
            x0 = y == a.y ? a.x : 0, x1 = y == b.y ? b.x : normal_width - 1;
        }
        if (normal_state.yank_mode != V_BLOCK)
        { // (the text only, not the spaces after it: what the yank copies)
            x1 = MIN(x1, normal_row_end(y));
        }
        for (s32 x = x0; x <= x1; x++)
        {
            normal_paint_cell(pane, x, y, app.opt.c_search_current, true);
        }
    }
}

// a visual block to each line's end: the selection is a rectangle to the longest line's end, and a shorter line's
// cells past its own end aren't lit, as Neovim shows it
static void normal_draw_block_ends(Pane *pane, s32 top, s32 bottom)
{
    Point a = normal_state.anchor, b = normal_state.cur;
    s32 left = a.x; // (the cursor's side is the end of each line)
    for (s32 y = MAX(MIN(a.y, b.y), top); y <= MIN(MAX(a.y, b.y), bottom - 1); y++)
    {
        for (s32 x = MAX(normal_row_end(y) + 1, left); x < normal_width; x++)
        {
            ScreenCell *c = normal_screen_cell(pane, x, y);
            if (c)
            {
                c->attrs &= (u16)~SCELL_SELECTED;
            }
        }
    }
}

// the yank's light goes out
static void normal_tick(f64 now, f64 *wake)
{
    if (!normal_state.yank_until)
    {
        return;
    }
    if (now < normal_state.yank_until)
    {
        *wake = MIN(*wake, normal_state.yank_until);
        return;
    }
    normal_state.yank_until = 0;
    Pane *pane = app_pane_by_gen(normal_state.yank_gen);
    if (pane)
    {
        pane->dirty = pane->redraw = true;
    }
}

static void normal_draw_match(Pane *pane, Point start, Point end, s32 top, s32 bottom, bool current)
{
    for (s32 y = MAX(start.y, top); y <= MIN(end.y, bottom - 1); y++)
    {
        s32 x0 = y == start.y ? start.x : 0, x1 = y == end.y ? end.x : normal_width - 1;
        for (s32 x = x0; x <= x1; x++)
        {
            normal_paint_cell(pane, x, y, current ? app.opt.c_search_current : app.opt.c_search, current);
        }
    }
}

static void normal_after_draw(Pane *pane)
{
    bool lit = normal_state.yank_until > 0 && normal_state.yank_gen == pane->gen; // (NORMAL may have moved since)
    bool block_ends = normal_block_to_end();
    if (!normal_state.on || pane->gen != normal_state.gen || (!normal_has_matches() && !lit && !block_ends) ||
        !normal_begin())
    {
        return;
    }
    s32 top, bottom; // [top, bottom)
    viewport_visible(pane, &top, &bottom);
    top += (s32)view_off, bottom = (s32)view_off + MIN(bottom + 1, (s32)view_len);
    if (block_ends)
    {
        normal_draw_block_ends(pane, top, bottom);
    }
    if (lit)
    {
        normal_draw_yank(pane, top, bottom);
    }
    // the first match that ends on or after the top row
    s32 lo = 0, hi = normal_state.match_count;
    while (lo < hi)
    {
        s32 mid = (lo + hi) / 2;
        if (normal_state.matches[mid].end.y < top)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }
    for (s32 i = lo; i < normal_state.match_count && normal_state.matches[i].start.y < bottom; i++)
    {
        normal_draw_match(pane, normal_state.matches[i].start, normal_state.matches[i].end, top, bottom,
                          i == normal_state.cur_match);
    }
    // the rows above the matches that are kept
    Point from = {0, top}, to = normal_matches_from(), start, end;
    to = to.y < bottom ? to : (Point){0, bottom};
    s32 above = (s32)normal_searching.needle.len / MAX(normal_width, 1) + 1; // (one can begin there, and wrap)
    for (; above > 0 && from.y > 0 && normal_load_row(from.y - 1) && normal_row_text.wrap; above--)
    {
        from.y--;
    }
    while (normal_state.match_more && normal_match_look(from, to, false, &start, &end, INFINITY))
    {
        normal_draw_match(pane, start, end, top, bottom,
                          normal_state.cur_match < 0 && !normal_point_compare(start, normal_state.cur));
        from = (Point){start.x + 1, start.y};
    }
}

static void normal_compose(void)
{
    if (!normal_state.on)
    {
        return;
    }
    Pane *pane = app_pane_by_gen(normal_state.gen);
    if (!pane || pane_focused() != pane)
    {
        return; // (normal_sync moves it before the next frame)
    }
    if (!normal_begin())
    {
        return;
    }
    if (normal_state.follow && !normal_state.vmode && view_off + view_len >= (u64)normal_rows)
    {
        normal_cursor_to_program();
    }
    s32 x = normal_state.cur.x, y = normal_state.cur.y - (s32)view_off;
    if (y < 0 || !viewport_to_window(pane, &x, &y))
    {
        return;
    }
    app.cursor_x = pane->x + x;
    app.cursor_y = pane->y + y;
    app.cursor_block = true;
}

static bool normal_point_in_view(Pane *pane, s32 *x, s32 *y)
{
    if (!normal_state.on || pane->gen != normal_state.gen || !normal_begin())
    {
        return normal_place_in_view(pane, x, y);
    }
    *x = normal_state.cur.x, *y = normal_state.cur.y - (s32)view_off;
    return *y >= 0;
}

static bool normal_cursor_in_view(u64 *gen, s32 *x, s32 *y)
{
    if (!normal_begin())
    {
        return false;
    }
    s32 window_x = normal_state.cur.x, window_y = normal_state.cur.y - (s32)view_off;
    *gen = normal_pane->gen, *x = window_x, *y = window_y;
    return window_y >= 0 && viewport_to_window(normal_pane, &window_x, &window_y);
}

static bool normal_status(ModeStatus *status)
{
    if (!normal_state.on)
    {
        return false;
    }
    const char *mode = normal_state.vmode == V_CHAR    ? "VISUAL"
                       : normal_state.vmode == V_LINE  ? "V-LINE"
                       : normal_state.vmode == V_BLOCK ? "V-BLOCK"
                                                       : "NORMAL";
    char keys[40] = ""; // a count and NORMAL_MAX_KEYS keys
    u64 k = 0;
    if (normal_state.op_count)
    {
        k += (u64)snprintf(keys + k, sizeof keys - k, "%d", normal_state.op_count);
    }
    if (normal_state.op)
    {
        k += (u64)snprintf(keys + k, sizeof keys - k, "%s", normal_op_keys[normal_state.op]);
    }
    if (normal_state.count)
    {
        k += (u64)snprintf(keys + k, sizeof keys - k, "%d", normal_state.count);
    }
    for (s32 i = 0; i < normal_state.sequence_count && k < sizeof keys - 8; i++)
    {
        char one[24];
        key_name(normal_state.seq[i], one, sizeof one);
        k += (u64)snprintf(keys + k, sizeof keys - k, "%s", one);
    }
    if (normal_state.wait_char >= 0 && k < sizeof keys - 2)
    {
        snprintf(keys + k, sizeof keys - k, "…");
    }
    char where[32] = "";
    Pane *pane = app_pane_by_gen(normal_state.gen);
    if (pane && pane->term)
    {
        GhosttyTerminalScrollbar sb = {0};
        ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &sb);
        if (normal_state.match_count && normal_state.cur_match >= 0)
        {
            snprintf(where, sizeof where, "[%d/%d%s] %d/%d", normal_state.cur_match + 1, normal_state.match_count,
                     normal_state.match_more ? "+" : "", normal_state.cur.y + 1, (s32)sb.total);
        }
        else if (normal_state.match_more)
        { // (on one above those kept: its number isn't known)
            snprintf(where, sizeof where, "[%d+] %d/%d", normal_state.match_count, normal_state.cur.y + 1,
                     (s32)sb.total);
        }
        else
        {
            snprintf(where, sizeof where, "%d/%d", normal_state.cur.y + 1, (s32)sb.total);
        }
    }
    copy_text(status->mode, sizeof status->mode, mode);
    copy_text(status->keys, sizeof status->keys, keys);
    copy_text(status->where, sizeof status->where, where);
    return true;
}
