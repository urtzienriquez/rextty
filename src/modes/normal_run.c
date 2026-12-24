// Entering and leaving NORMAL mode, and running its commands.

static void normal_reset_keys(void)
{
    normal_state.sequence_count = 0;
    normal_state.count = 0;
    normal_state.op = OP_NONE;
    normal_state.op_count = 0;
    normal_state.wait_char = -1;
}

static void normal_enter(bool by_wheel)
{
    Pane *pane = pane_focused();
    if (!pane || !pane->term)
    {
        notify(true, "NORMAL mode: no window");
        return;
    }
    if (normal_state.on)
    {
        return;
    }
    normal_binds_default();
    normal_state.on = true;
    normal_state.gen = pane->gen;
    normal_state.by_wheel = by_wheel;
    normal_state.follow = !by_wheel;
    normal_state.follow_output = false;
    normal_state.follow_bottom = false;
    normal_state.answer_until = 0;
    normal_state.vmode = V_NONE;
    normal_state.want_x = 0;
    normal_state.last_find = -1;
    normal_matches_clear();
    normal_reset_keys();
    normal_begin();
    if (by_wheel)
    {
        normal_place_drop(pane);
    }
    normal_state.entered = normal_program_cursor();
    if (by_wheel || !normal_place_restore()) // (back on a pane it left: where it was)
    {
        // start on the terminal's cursor (or the bottom of the screen when it's scrolled away)
        normal_state.cur = normal_program_cursor();
        normal_cursor_into_view();
        normal_state.want_x = normal_state.cur.x;
        if (!by_wheel)
        {
            normal_edit_entered(true); // (as Neovim's cursor when insert mode ends)
        }
        normal_state.entered = normal_state.cur;
    }
    ghostty_terminal_set(normal_term, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
    normal_pane->dirty = true;
    app.bar_dirty = true;
}

// NORMAL mode off its pane. keep_place: another pane takes the focus, and this one keeps its cursor and its view for
// when NORMAL mode comes back (normal_place_keep); else the view goes back to the bottom, where the program writes.
static void normal_leave(bool keep_place)
{
    if (!normal_state.on)
    {
        return;
    }
    if (normal_state.search_typing)
    {
        picker_close();
    }
    if (normal_begin())
    {
        normal_visual_marks();
        mark_set_at('"', normal_pane, normal_state.cur); // ('" : where NORMAL mode left the pane, as Neovim's)
        ghostty_terminal_set(normal_term, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
        if (keep_place)
        {
            normal_place_keep();
        }
        else
        {
            GhosttyTerminalScrollViewport s = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
            ghostty_terminal_scroll_viewport(normal_term, s);
        }
        normal_pane->dirty = normal_pane->redraw = true;
    }
    normal_search_close();
    normal_state.yank_until = 0; // (its light goes with NORMAL: the pane is drawn again above)
    normal_state.on = false;
    normal_reset_keys();
    app.bar_dirty = true;
}

static void normal_exit(void)
{
    normal_leave(false);
}

static void normal_pane_gone(Pane *pane)
{
    normal_place_drop(pane);
    if (!normal_state.on || pane->gen != normal_state.gen)
    {
        return;
    }
    normal_state.on = false; // (first: the search prompt's callback mustn't go looking for panes being freed)
    if (normal_state.search_typing)
    {
        picker_close();
    }
    normal_search_close(); // (before its terminal goes)
    normal_reset_keys();
    app.bar_dirty = true;
}

static void normal_free(void)
{
    if (normal_state.on)
    {
        Pane *pane = app_pane_by_gen(normal_state.gen);
        if (pane)
        {
            normal_pane_gone(pane);
        }
    }
    normal_state.on = false;
    normal_search_close();
    normal_binds_free();
    buffer_free(&normal_state.register_text);
    normal_edit_free();
    normal_box_free();
}

// ---------------------------------------------------------------------------
// running a command

static void normal_moved(void)
{ // the cursor moved: the view, the selection, the bar
    normal_show_cursor();
    if (normal_state.vmode)
    {
        normal_update_selection();
    }
    app.bar_dirty = true;
}

static void normal_set_visual(s32 mode)
{
    if (normal_state.vmode == mode)
    {
        normal_visual_marks();
        normal_state.vmode = V_NONE; // (v again leaves it, as in Neovim)
    }
    else
    {
        if (!normal_state.vmode)
        {
            normal_state.anchor = normal_state.cur;
        }
        normal_state.vmode = mode;
    }
    normal_update_selection();
}

// gv, Neovim's: '< to '> selected again, as they were (during a selection: the two change places)
static void normal_visual_again(void)
{
    Point start, end;
    s32 mode = normal_pane->visual_mode;
    bool to_end = normal_pane->visual_to_end;
    if (!mode || mark_where('<', &start) != MARK_HERE || mark_where('>', &end) != MARK_HERE)
    {
        notify(false, "nothing was selected here yet");
        return;
    }
    normal_visual_marks();
    normal_state.vmode = mode;
    normal_state.anchor = start, normal_state.cur = end;
    normal_clamp(&normal_state.anchor), normal_clamp(&normal_state.cur);
    normal_state.want_x = to_end ? INT_MAX : normal_state.cur.x;
    normal_moved();
}

static bool normal_where(Pane **pane, Point *cursor)
{
    if (!normal_begin())
    {
        return false;
    }
    *pane = normal_pane, *cursor = normal_state.cur;
    return true;
}

static void normal_go_to(Point at, bool first_char)
{
    if (!normal_begin())
    {
        return;
    }
    normal_clamp(&at);
    if (first_char)
    {
        at.x = normal_first_char(at.y);
    }
    normal_state.cur = at;
    normal_state.want_x = at.x;
    normal_state.follow = normal_state.follow_bottom = false;
    normal_show_jump();
    normal_moved();
}

// the view by lines, the cursor kept in it
static void normal_scroll_by(s32 lines)
{
    normal_scroll_to((u64)MAX((s64)view_off + lines, 0));
    normal_cursor_into_view();
    if (normal_state.vmode)
    {
        normal_update_selection();
    }
    app.bar_dirty = true;
}

// An operator with w from a, on a line's last word: w goes to the next line's first (at b), the operator only to the
// line's end, as Neovim's
static bool normal_word_ends_line(Point a, Point b)
{
    return b.y > a.y && !normal_empty_row(b.y) && normal_first_char(b.y) == b.x && !normal_empty_row(b.y - 1) &&
           normal_load_row(b.y - 1) && !normal_row_text.wrap &&
           normal_point_compare((Point){normal_line_end(b.y - 1), b.y - 1}, a) >= 0;
}

static void normal_run_command(s32 cmd, s32 count, u32 ch)
{
    s32 kind = normal_commands[cmd].kind, flags = normal_commands[cmd].flags;
    if (cmd != A_ESCAPE && cmd != A_TERMINAL)
    {
        normal_state.follow = normal_state.follow_output = normal_state.follow_bottom = false;
        normal_state.answer_until = 0;
    }
    normal_edit_begin(cmd, count, ch);
    if (kind == MOTION)
    {
        Point t;
        if (normal_state.op == OP_CHANGE && (cmd == M_WORD || cmd == M_BIGWORD) &&
            !normal_is_blank(normal_codepoint_at(normal_state.cur)))
        { // cw on a word changes to its end, as Neovim's (and on its last character, that one)
            Point next = {normal_state.cur.x + 1, normal_state.cur.y};
            next.x += next.x < normal_width && normal_is_tail(next);
            bool big = cmd == M_BIGWORD;
            bool on_last = next.x >= normal_width || normal_class(next, big) != normal_class(normal_state.cur, big);
            if (on_last && count <= 1)
            {
                normal_state.op = OP_NONE;
                normal_edit_range(OP_CHANGE, normal_state.cur, normal_state.cur, V_CHAR);
                return;
            }
            count -= on_last; // (this one is the first word)
            cmd = cmd == M_WORD ? M_END : M_BIGEND, flags = normal_commands[cmd].flags;
        }
        if (!normal_motion(cmd, normal_state.cur, count, ch, &t))
        {
            normal_state.op = OP_NONE;
            return;
        }
        if ((flags & JUMP) && !normal_state.op)
        {
            jump_store_here(); // (where it was: <C-o> comes back)
        }
        if (normal_state.op)
        { // an operator + motion
            s32 op = normal_state.op;
            normal_state.op = OP_NONE;
            Point a = normal_state.cur, b = t;
            if (normal_point_compare(a, b) > 0)
            {
                a = t, b = normal_state.cur;
            }
            s32 mode = flags & LINEWISE ? V_LINE : V_CHAR;
            if (mode == V_CHAR && !(flags & INCLUSIVE))
            { // exclusive: up to the cell before it
                if (normal_point_compare(a, b) == 0)
                {
                    return;
                }
                if ((cmd == M_WORD || cmd == M_BIGWORD) && normal_word_ends_line(a, b))
                {
                    b = (Point){normal_line_end(b.y - 1), b.y - 1};
                }
                else if (!normal_back(&b))
                {
                    return;
                }
            }
            if (op != OP_YANK)
            {
                normal_edit_range(op, a, b, mode);
                return;
            }
            normal_yank_range(a, b, mode);
            normal_after_yank(a);
            return;
        }
        normal_state.cur = t;
        if (cmd == M_LINE_END)
        {
            normal_state.want_x = INT_MAX;
        }
        else if (cmd != M_UP && cmd != M_DOWN)
        {
            normal_state.want_x = t.x;
        }
        else
        {
            normal_state.cur.x =
                normal_state.want_x == INT_MAX ? normal_line_end(t.y) : MIN(normal_state.want_x, normal_width - 1),
            normal_clamp(&normal_state.cur);
        }
        if (cmd == M_BOTTOM && count < 1 && !normal_state.vmode)
        { // G: it stays there as output comes, till a key moves it
            normal_state.follow_bottom = true;
            normal_cursor_to_bottom();
        }
        if (cmd == M_SEARCH_NEXT || cmd == M_SEARCH_PREV)
        {
            normal_center_cursor();
        }
        else if (flags & JUMP)
        {
            normal_show_jump();
        }
        normal_moved();
        return;
    }
    if (kind == OBJECT)
    {
        Point a, b;
        bool linewise;
        if (!normal_object(cmd, normal_state.cur, &a, &b, &linewise))
        {
            normal_state.op = OP_NONE;
            return;
        }
        if (normal_state.op)
        {
            s32 op = normal_state.op;
            normal_state.op = OP_NONE;
            if (op != OP_YANK)
            {
                normal_edit_range(op, a, b, linewise ? V_LINE : V_CHAR);
                return;
            }
            normal_yank_range(a, b, linewise ? V_LINE : V_CHAR);
            normal_after_yank(a);
            return;
        }
        normal_state.vmode = linewise ? V_LINE : normal_state.vmode == V_BLOCK ? V_BLOCK : V_CHAR;
        normal_state.anchor = a, normal_state.cur = b;
        normal_state.want_x = b.x;
        normal_moved();
        return;
    }
    s32 n = count < 1 ? 1 : count;
    switch (cmd)
    {
        case A_SCROLL_UP:
        case A_SCROLL_DOWN:
            normal_scroll_by(cmd == A_SCROLL_UP ? -n : n);
            break;
        case A_CENTER:
            normal_center_cursor();
            break;
        case A_VIEW_TOP:
            normal_scroll_to((u64)normal_state.cur.y);
            normal_pane->view_put = VIEWPORT_TOP;
            break;
        case A_VIEW_BOTTOM:
            normal_scroll_to((u64)MAX((s64)normal_state.cur.y - (s64)view_len + 1, 0));
            normal_pane->view_put = VIEWPORT_BOTTOM;
            break;
        case A_SEARCH:
        case A_SEARCH_BACK:
            normal_search_open(cmd == A_SEARCH_BACK);
            break;
        case A_SEARCH_WORD:
        case A_SEARCH_WORD_BACK:
            jump_store_here();
            normal_search_word(cmd == A_SEARCH_WORD_BACK);
            normal_state.want_x = normal_state.cur.x;
            normal_moved();
            break;
        case A_VISUAL:
            normal_set_visual(V_CHAR);
            break;
        case A_VISUAL_LINE:
            normal_set_visual(V_LINE);
            break;
        case A_VISUAL_BLOCK:
            normal_set_visual(V_BLOCK);
            break;
        case A_VISUAL_AGAIN:
            normal_visual_again();
            break;
        case A_OTHER_END: {
            Point t = normal_state.cur;
            normal_state.cur = normal_state.anchor, normal_state.anchor = t;
            normal_state.want_x = normal_state.cur.x;
            normal_moved();
            break;
        }
        case A_YANK:
            if (normal_state.vmode)
            {
                Point a = normal_point_compare(normal_state.anchor, normal_state.cur) <= 0 ? normal_state.anchor
                                                                                           : normal_state.cur;
                if (normal_state.vmode == V_BLOCK)
                {
                    a = (Point){normal_block_to_end() ? normal_state.anchor.x
                                                      : MIN(normal_state.anchor.x, normal_state.cur.x),
                                MIN(normal_state.anchor.y, normal_state.cur.y)};
                }
                normal_yank_range(normal_state.anchor, normal_state.cur, normal_state.vmode);
                normal_after_yank(a);
            }
            else
            {
                normal_state.op = OP_YANK; // (y waits for a motion or an object)
                normal_state.op_count = count;
            }
            break;
        case A_DELETE:
        case A_CHANGE:
        case A_SWAP_CASE:
        case A_LOWER:
        case A_UPPER: {
            s32 op = cmd == A_DELETE      ? OP_DELETE
                     : cmd == A_CHANGE    ? OP_CHANGE
                     : cmd == A_SWAP_CASE ? OP_SWAP_CASE
                     : cmd == A_LOWER     ? OP_LOWER
                                          : OP_UPPER;
            if (normal_state.vmode)
            {
                normal_edit_selection(op);
            }
            else
            {
                normal_state.op = op; // (waits for a motion or an object)
                normal_state.op_count = count;
            }
            break;
        }
        case A_LINES:
            if (normal_state.op != OP_YANK)
            { // dd, cc, g~~...: count lines from the cursor's
                s32 op = normal_state.op;
                normal_state.op = OP_NONE;
                Point b = {normal_state.cur.x, MIN(normal_state.cur.y + n - 1, normal_rows - 1)};
                normal_edit_range(op, normal_state.cur, b, V_LINE);
                break;
            }
            // (yy:)
            // fall through
        case A_YANK_LINE: {
            normal_state.op = OP_NONE;
            Point a = normal_state.vmode ? normal_state.anchor : normal_state.cur,
                  b = normal_state.vmode
                          ? normal_state.cur
                          : (Point){normal_state.cur.x, MIN(normal_state.cur.y + n - 1, normal_rows - 1)};
            if (normal_point_compare(a, b) > 0)
            {
                Point t = a;
                a = b, b = t;
            }
            normal_yank_range(a, b, V_LINE);
            normal_after_yank((Point){normal_state.cur.x, a.y});
            break;
        }
        case A_YANK_TO_END: {
            Point e = {normal_line_end(normal_state.cur.y), normal_state.cur.y};
            if (normal_point_compare(e, normal_state.cur) < 0)
            {
                e = normal_state.cur;
            }
            normal_yank_range(normal_state.cur, e, V_CHAR);
            normal_after_yank(normal_state.cur);
            break;
        }
        case A_DELETE_CHAR:
        case A_DELETE_BEFORE:
        case A_SUBSTITUTE:
        case A_SUBSTITUTE_LINE:
        case A_CHANGE_TO_END:
        case A_DELETE_TO_END:
        case A_REPLACE_CHAR:
        case A_SWAP_CASE_CHAR:
        case A_PUT_AFTER:
        case A_PUT_BEFORE:
        case A_UNDO:
        case A_REDO:
        case A_INSERT:
        case A_APPEND:
        case A_INSERT_START:
        case A_APPEND_END:
            normal_edit_command(cmd, count, ch);
            break;
        case A_REPEAT:
            normal_edit_repeat(count);
            break;
        case A_ESCAPE:
            if (normal_state.op)
            {
                normal_state.op = OP_NONE;
            }
            else if (normal_state.vmode)
            {
                normal_visual_marks();
                normal_state.vmode = V_NONE, normal_update_selection();
            }
            else if (normal_has_matches())
            {
                normal_matches_clear(), normal_pane->dirty = normal_pane->redraw = true;
            }
            else if (normal_state.by_wheel)
            {
                mode_set(MODE_TERMINAL);
            }
            break;
        case A_TERMINAL:
            mode_set(MODE_TERMINAL);
            return;
        case A_OPEN_LINK: {
            char url[LINK_MAX_BYTES + 1];
            clear_error();
            bool is_link = pane_url_at(normal_term, GHOSTTY_POINT_TAG_SCREEN, normal_state.cur.x, normal_state.cur.y,
                                       url, sizeof url);
            if (is_link ? link_open(url) : file_open_at_cursor(url, sizeof url))
            {
                notify_failure(NULL);
            }
            else
            {
                notify(false, "opened %.200s", url);
            }
            break;
        }
        case A_HELP_FOLLOW:
        case A_HELP_BACK:
        case A_HELP_FORWARD:
            clear_error();
            if ((cmd == A_HELP_FOLLOW ? help_follow() : help_jump(cmd == A_HELP_BACK ? -1 : 1)))
            {
                notify_failure(NULL);
            }
            break;
        case A_MARK:
            clear_error();
            if (mark_set(ch))
            {
                notify_failure(NULL);
            }
            break;
        case A_JUMP_BACK:
        case A_JUMP_FORWARD:
            clear_error();
            if (cmd == A_JUMP_BACK ? jump_back(count) : jump_forward(count))
            {
                notify_failure(NULL);
            }
            return; // (NORMAL mode may be on another pane now)
        case A_HELP: {
            char word[256];
            clear_error();
            if (link_box_at_cursor())
            {
                break; // (a link: where it goes, as Neovim's hover)
            }
            if (!normal_word_under_cursor(true, word, sizeof word))
            {
                notify(false, "no word under the cursor");
            }
            else if (help_word(word))
            {
                notify_failure(NULL);
            }
            break;
        }
        default:
            break;
    }
    app.bar_dirty = true;
}

// a NORMAL command, then the tutor told (after: a lesson redrawn keeps where the command put the cursor)
static void normal_run(s32 cmd, s32 count, u32 ch)
{
    bool applies = normal_state.op != OP_NONE; // (a motion or an object after an operator: the operator's command)
    s32 kind = normal_commands[cmd].kind;
    if (applies || (kind == ACTION && !(normal_commands[cmd].flags & MOVES)))
    {
        mode_trip_done(); // (first: an operator waiting for its motion keeps the trip until it applies)
    }
    normal_run_command(cmd, count, ch);
    tutor_note_normal(normal_commands[cmd].name);
}

static void normal_run_named(const char *name)
{
    s32 cmd = normal_command_by_name(name);
    if (cmd >= 0 && normal_active())
    {
        normal_run(cmd, 1, 0);
    }
}
