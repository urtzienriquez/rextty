// The mouse: click to focus, wheel to scroll, drag borders, and the rest to the pane.

static bool pane_mode_on(GhosttyTerminal t, GhosttyMode mode)
{
    GhosttyTerminalModeConfig m = {mode, false};
    return t && ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_MODE, &m) == GHOSTTY_SUCCESS && m.value;
}

static bool pane_wants_mouse(Pane *pane)
{
    bool on = false;
    return pane && pane->term &&
           ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, &on) == GHOSTTY_SUCCESS && on;
}

// a button at a cell of the pane's terminal, as its program reads the mouse
static void mouse_send(Pane *pane, s32 button, bool release, s32 x, s32 y)
{
    char buf[64];
    s32 n;
    if (pane_mode_on(pane->term, GHOSTTY_MODE_MOUSE_FORMAT_SGR_PIXELS) && app.cell_w > 0)
    {
        n = snprintf(buf, sizeof buf, "\x1b[<%d;%d;%d%c", button, x * app.cell_w + 1, y * app.cell_h + 1,
                     release ? 'm' : 'M');
    }
    else if (pane_mode_on(pane->term, GHOSTTY_MODE_MOUSE_FORMAT_SGR))
    {
        n = snprintf(buf, sizeof buf, "\x1b[<%d;%d;%d%c", button, x + 1, y + 1, release ? 'm' : 'M');
    }
    else
    { // the old encoding: a byte per value. Rex takes text: past 127 a byte alone isn't any, and nothing is sent
        s32 b = release ? 3 | (button & ~3) : button;
        if ((release && (button & 64)) || MAX(b, MAX(x, y) + 1) > 127 - 32)
        {
            return;
        }
        n = snprintf(buf, sizeof buf, "\x1b[M%c%c%c", (char)(32 + b), (char)(32 + x + 1), (char)(32 + y + 1));
    }
    pane_input_send_to(pane, buf, (u64)n);
}

// a mouse event, in the pane's own coordinates and encoding
static void mouse_to_pane(Pane *pane, const Mouse *m)
{
    if (m->no_forward)
    {
        return;
    }
    bool motion = m->button & 32;
    if (motion)
    {
        bool any = pane_mode_on(pane->term, GHOSTTY_MODE_MOUSE_EVENT_ANY);
        bool drag = pane_mode_on(pane->term, GHOSTTY_MODE_MOUSE_EVENT_BUTTON);
        if (!any && !(drag && (m->button & 3) != 3))
        {
            return;
        }
    }
    if (pane->w <= 0 || pane->h <= 0)
    { // (hidden since the drag began, by a zoom or a smaller window: no cell to name)
        return;
    }
    s32 x = MIN(MAX(m->x - pane->x, 0), pane->w - 1), y = MIN(MAX(m->y - pane->y, 0), pane->h - 1);
    viewport_from_window(pane, &x, &y);
    mouse_send(pane, m->button, m->release, x, y);
}

static bool mouse_on_primary(Pane *pane)
{
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    return screen == GHOSTTY_TERMINAL_SCREEN_PRIMARY;
}

static bool pane_has_scrollback(Pane *pane)
{
    u64 n = 0;
    return ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, &n) == GHOSTTY_SUCCESS && n > 0;
}

static void pane_scroll(Pane *pane, s32 lines)
{
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
    if (screen != GHOSTTY_TERMINAL_SCREEN_PRIMARY)
    {
        // the alternate screen has no scrollback: arrow keys (what Ghostty does)
        if (!pane_mode_on(pane->term, GHOSTTY_MODE_MOUSE_ALTERNATE_SCROLL))
        {
            return;
        }
        bool app_keys = pane_mode_on(pane->term, GHOSTTY_MODE_CURSOR_KEYS);
        const char *seq = lines < 0 ? (app_keys ? "\x1bOA" : "\x1b[A") : (app_keys ? "\x1bOB" : "\x1b[B");
        for (s32 i = 0; i < MIN(abs(lines), 200); i++)
        {
            pane_input_send_to(pane, seq, 3);
        }
        return;
    }
    GhosttyTerminalScrollViewport s = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA};
    s.value.delta = lines;
    ghostty_terminal_scroll_viewport(pane->term, s);
    pane->dirty = true;
}

static void pane_scroll_focused(s32 lines)
{
    Pane *pane = pane_focused();
    if (pane && pane->term)
    {
        if (lines >= 1000000)
        {
            pane_scroll_to_bottom(pane);
        }
        else
        {
            pane_scroll(pane, lines);
        }
    }
}

static void mouse_resize_divider(s32 i, s32 a)
{ // put divider i a cells into its split
    const Divider *d = &app.divs[i];
    s32 usable = d->size - 1, lo, hi;
    if (usable < 2)
    {
        return;
    }
    view_side_limits(usable, d->min_a, d->min_b, &lo, &hi);
    a = MIN(MAX(a, lo), hi);
    if (a == (d->vertical ? d->x : d->y) - d->start)
    {
        return; // (already as far as it goes)
    }
    Buffer b = {0};
    buffer_printf(&b, "\"direction\":\"%s\",\"ratio\":%.4f", d->vertical ? "horizontal" : "vertical", (f64)a / usable);
    json_kv(&b, "before_block_id", d->before);
    json_kv(&b, "after_block_id", d->after);
    session_call("session.resize_pane", (char *)b.p);
    buffer_free(&b);
    draw_sizes_show();
}

static s32 mouse_divider_at(Pane *p, bool vertical)
{ // the nearest border of p's split along an axis
    s32 best = -1;
    for (s32 i = 0; i < app.divider_count; i++)
    {
        const Divider *d = &app.divs[i];
        if (d->vertical != vertical)
        {
            continue;
        }
        bool inside =
            vertical
                ? p->x >= d->start && p->x + p->w <= d->start + d->size && p->y >= d->y && p->y + p->h <= d->y + d->len
                : p->y >= d->start && p->y + p->h <= d->start + d->size && p->x >= d->x && p->x + p->w <= d->x + d->len;
        if (inside && (best < 0 || d->size < app.divs[best].size))
        {
            best = i;
        }
    }
    return best;
}

static void pane_resize_focused(s32 dx, s32 dy)
{
    Pane *pane = pane_focused();
    if (!pane)
    {
        return;
    }
    s32 i = mouse_divider_at(pane, dx != 0);
    if (i < 0)
    {
        return;
    }
    const Divider *d = &app.divs[i];
    s32 a = d->vertical ? d->x - d->start : d->y - d->start;
    mouse_resize_divider(i, a + (dx ? dx : dy));
}

static void pane_focus_block(const char *id)
{
    view_focus(NULL, id);
}

// Clicking on the line at a shell's prompt moves the cursor there (Ghostty's cursor-click-to-move): the shell gets
// left or right arrows, one per character between the cursor and the cell (x, y in the pane). Only on the line being
// typed (the rows it wraps onto too), the pane at its bottom, and the program not reading the mouse.
static void mouse_click_moves_cursor(Pane *pane, s32 x, s32 y)
{
    GhosttyTerminalScrollbar bar = {0};
    u16 cursor_x = 0, cursor_y = 0;
    if (!pane->term || !pane->at_prompt || pane_wants_mouse(pane) || !mouse_on_primary(pane) ||
        ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar) != GHOSTTY_SUCCESS ||
        bar.offset + bar.len != bar.total)
    {
        return;
    }
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_CURSOR_X, &cursor_x);
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_CURSOR_Y, &cursor_y);
    s32 from_y = MIN(y, (s32)cursor_y), to_y = MAX(y, (s32)cursor_y);
    for (s32 row = from_y; row < to_y; row++)
    {
        if (!pane_row_wraps(pane->term, GHOSTTY_POINT_TAG_ACTIVE, row))
        {
            return; // (another line)
        }
    }
    bool right = y > (s32)cursor_y || (y == (s32)cursor_y && x > (s32)cursor_x);
    s32 ax = right ? cursor_x : x, ay = right ? cursor_y : y, bx = right ? x : cursor_x, by = right ? y : cursor_y;
    u16 columns = 0;
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_COLS, &columns);
    s32 count = 0;
    for (s32 row = ay, column = ax; row < by || (row == by && column < bx); column++)
    {
        if (column >= columns)
        {
            column = -1, row++;
            continue;
        }
        GhosttyPoint point = {.tag = GHOSTTY_POINT_TAG_ACTIVE,
                              .value = {.coordinate = {.x = (u16)column, .y = (u32)row}}};
        GhosttyGridRef ref = {0};
        GhosttyCell cell;
        u32 cp = 0;
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        if (ghostty_terminal_grid_ref(pane->term, point, &ref) != GHOSTTY_SUCCESS ||
            ghostty_grid_ref_cell(&ref, &cell) != GHOSTTY_SUCCESS)
        {
            continue;
        }
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
        if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL || wide == GHOSTTY_CELL_WIDE_SPACER_HEAD)
        {
            continue; // (a wide character's other half: one character, one arrow)
        }
        if (right && !cp)
        {
            break; // (past the end of what is typed)
        }
        count++;
    }
    pane_input_send_key(pane, (Key){.cp = right ? KEY_RIGHT : KEY_LEFT}, MIN(count, 2000));
}

// the divider between these two blocks (-1: none now)
static s32 mouse_divider_find(const char *before, const char *after)
{
    for (s32 i = 0; i < app.divider_count; i++)
    {
        if (!strcmp(app.divs[i].before, before) && !strcmp(app.divs[i].after, after))
        {
            return i;
        }
    }
    return -1;
}

static void mouse_handle(const Mouse *m)
{
    app_claim();
    bool wheel = m->button & 64, motion = m->button & 32;
    bool sideways = wheel && (m->button & 2); // (a wheel tilted, two fingers: 66 left, 67 right)
    s32 bar_row = app.opt.bar == 1 ? 0 : app.opt.bar == 2 ? app.rows - 1 : -1;
    // dragging a border
    if (app.drag_div >= 0)
    {
        s32 i = mouse_divider_find(app.drag_before, app.drag_after); // (gone with a relayout: nothing to move)
        if (i >= 0 && (m->release || motion))
        {
            const Divider *d = &app.divs[i];
            mouse_resize_divider(i, (d->vertical ? m->x : m->y) - d->start);
        }
        if (m->release)
        {
            app.drag_div = -1;
        }
        return;
    }
    // a drag that began in a pane stays with it
    if (app.drag_pane_gen && (motion || m->release))
    {
        Pane *pane = pane_by_gen(app.drag_pane_gen);
        if (pane && pane_wants_mouse(pane))
        {
            mouse_to_pane(pane, m);
        }
        else if (pane && m->release && app.click_plain && m->x == app.click_x && m->y == app.click_y &&
                 app.mode == MODE_TERMINAL && !strcmp(pane->block_id, app.focused))
        {
            s32 x = m->x - pane->x, y = m->y - pane->y;
            viewport_from_window(pane, &x, &y);
            mouse_click_moves_cursor(pane, x, y);
        }
        if (m->release)
        {
            app.drag_pane_gen = 0;
        }
        return;
    }
    if (m->y == bar_row)
    {
        if (!wheel && !motion && !m->release)
        {
            for (s32 i = 0; i < app.bar_tab_count; i++)
            {
                if (m->x >= app.tab_x[i] && m->x < app.tab_x[i] + app.tab_w[i])
                {
                    char cmd[32];
                    snprintf(cmd, sizeof cmd, "tabnext %d", i + app.opt.tab_base_index);
                    command_run(cmd);
                }
            }
            for (s32 i = 0; i < app.bar_session_count; i++)
            { // (another session's agents: the first of the most urgent)
                const BarSession *item = &app.bar_sessions[i];
                if (m->x >= item->x && m->x < item->x + item->w)
                {
                    navigation_defer_switch(item->session_id, item->block_id);
                }
            }
        }
        else if (wheel && !sideways)
        {
            command_run(m->button & 1 ? "tabnext" : "tabprevious");
        }
        return;
    }
    Pane *pane = pane_at(m->x, m->y);
    s32 fl = pane_float_at(m->x, m->y);
    if (fl >= 0 && (!pane || pane->z != fl + 1))
    {
        return; // (a float's frame)
    }
    if (!pane)
    { // a border?
        if (motion || m->release || wheel)
        {
            return;
        }
        for (s32 i = 0; i < app.divider_count; i++)
        {
            const Divider *d = &app.divs[i];
            if (d->vertical ? m->x == d->x && m->y >= d->y && m->y < d->y + d->len
                            : m->y == d->y && m->x >= d->x && m->x < d->x + d->len)
            {
                app.drag_div = i;
                copy_text(app.drag_before, sizeof app.drag_before, d->before);
                copy_text(app.drag_after, sizeof app.drag_after, d->after);
                return;
            }
        }
        return;
    }
    if (wheel)
    {
        s32 lines = m->button & 1 ? 3 : -3;
        if (pane_wants_mouse(pane))
        {
            mouse_to_pane(pane, m);
        }
        else if (sideways)
        {
            return; // (only a program scrolls that way: rextty's rows are all in view)
        }
        else if (normal_on_pane(pane))
        {
            normal_wheel(lines);
        }
        else if (lines < 0 && app.opt.scroll_enters_normal && app.mode == MODE_TERMINAL && pane == pane_focused() &&
                 mouse_on_primary(pane) && pane_has_scrollback(pane))
        {
            mode_note(MODE_NORMAL); // (scrolling back: NORMAL mode, as in tmux; TERMINAL again at the bottom)
            normal_enter(true);
            app.bar_dirty = true;
            normal_wheel(lines);
        }
        else
        {
            pane_scroll(pane, lines);
        }
        return;
    }
    if (motion)
    {
        if (pane_wants_mouse(pane) && pane_mode_on(pane->term, GHOSTTY_MODE_MOUSE_EVENT_ANY))
        {
            mouse_to_pane(pane, m);
        }
        return;
    }
    if (!m->release)
    {
        if (strcmp(pane->block_id, app.focused) != 0)
        {
            u64 gen = pane->gen;
            navigation_history_reset();
            pane_focus_block(pane->block_id);
            pane = pane_by_gen(gen); // (the user's Lua ran, for the buffertype: it can have changed the session)
            if (!pane)
            {
                return;
            }
        }
        app.drag_pane_gen = pane->gen;
        app.click_x = m->x, app.click_y = m->y, app.click_plain = m->button == 0;
    }
    if (pane_wants_mouse(pane))
    {
        mouse_to_pane(pane, m);
    }
}
