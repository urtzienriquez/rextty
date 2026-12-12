// Drawing NORMAL mode over a pane: the cursor, the selection, the search's matches and the status.

static void normal_after_draw(Pane *p)
{
    if (!normal_state.on || p->gen != normal_state.gen || !normal_state.match_count || !normal_begin())
    {
        return;
    }
    const Options *o = &app.opt;
    s32 vis = (s32)MIN(view_len, (u64)p->h);
    s32 top = (s32)view_off, bottom = top + vis; // [top, bottom)
    // the first match that ends on or after the top row
    s32 lo = 0, hi = normal_state.match_count;
    while (lo < hi)
    {
        s32 mid = (lo + hi) / 2;
        if (normal_state.match_end[mid].y < top)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }
    for (s32 i = lo; i < normal_state.match_count && normal_state.match_start[i].y < bottom; i++)
    {
        bool current = i == normal_state.cur_match;
        for (s32 y = MAX(normal_state.match_start[i].y, top); y <= MIN(normal_state.match_end[i].y, bottom - 1); y++)
        {
            s32 x0 = y == normal_state.match_start[i].y ? normal_state.match_start[i].x : 0,
                x1 = y == normal_state.match_end[i].y ? normal_state.match_end[i].x : normal_width - 1;
            for (s32 x = x0; x <= x1 && x < p->w; x++)
            {
                s32 sx = p->x + x, sy = p->y + (y - top);
                if (sx < 0 || sy < 0 || sx >= app.scr.cols || sy >= app.scr.rows)
                {
                    continue;
                }
                ScreenCell *c = &app.scr.cur[(u64)sy * (u64)app.scr.cols + (u64)sx];
                c->bg = current ? o->c_search_current : o->c_search;
                if (current)
                {
                    c->fg = o->c_tab_bg;
                }
                c->attrs &= (u16) ~(GHOSTTY_STYLE_FLAG_INVERSE | SCELL_SELECTED);
            }
        }
    }
}

static void normal_compose(void)
{
    if (!normal_state.on)
    {
        return;
    }
    Pane *p = app_pane_by_gen(normal_state.gen);
    if (!p || pane_focused() != p)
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
    s32 vy = normal_state.cur.y - (s32)view_off;
    if (vy < 0 || vy >= p->h || normal_state.cur.x >= p->w)
    {
        return;
    }
    app.cursor_x = p->x + normal_state.cur.x;
    app.cursor_y = p->y + vy;
    app.cursor_block = true;
}

static void normal_key_label(Key k, char *buf, u64 n)
{
    if (!(k.mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)) && k.cp > ' ' && k.cp < 0x110000)
    {
        char u[5] = {0};
        utf8_encode((u32)k.cp, u);
        snprintf(buf, n, "%s", u);
    }
    else
    {
        key_name(k, buf, n);
    }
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
        k += (u64)snprintf(keys + k, sizeof keys - k, "y");
    }
    if (normal_state.count)
    {
        k += (u64)snprintf(keys + k, sizeof keys - k, "%d", normal_state.count);
    }
    for (s32 i = 0; i < normal_state.sequence_count && k < sizeof keys - 8; i++)
    {
        char one[24];
        normal_key_label(normal_state.seq[i], one, sizeof one);
        k += (u64)snprintf(keys + k, sizeof keys - k, "%s", one);
    }
    if (normal_state.wait_char >= 0 && k < sizeof keys - 2)
    {
        snprintf(keys + k, sizeof keys - k, "…");
    }
    char where[32] = "";
    Pane *p = app_pane_by_gen(normal_state.gen);
    if (p && p->term)
    {
        GhosttyTerminalScrollbar sb = {0};
        ghostty_terminal_get(p->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &sb);
        if (normal_state.match_count && normal_state.cur_match >= 0)
        {
            snprintf(where, sizeof where, "[%d/%d] %d/%d", normal_state.cur_match + 1, normal_state.match_count,
                     normal_state.cur.y + 1, (s32)sb.total);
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
