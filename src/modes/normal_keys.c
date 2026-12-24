// NORMAL mode's keys: counts, operators and sequences, matched against its keymap.

static char normal_mode_now(void)
{
    return normal_state.op ? 'o' : normal_state.vmode ? 'v' : 'n';
}

static const char *normal_mode_word(void)
{
    char mode = normal_mode_now();
    return mode == 'o' ? "operator" : mode == 'v' ? "visual" : "normal";
}

// the default for these keys: exactly (*exact) and whether a longer one starts with them
static void normal_lookup(const Key *keys, s32 count, bool unmapped, const Bind **exact, bool *longer)
{
    normal_binds_default();
    char mode = normal_mode_now();
    *exact = NULL;
    *longer = false;
    for (s32 i = 0; i < normal_bind_count; i++)
    {
        const Bind *b = &normal_binds[i];
        if (b->key_count < count || !strchr(b->modes, mode) || !keys_equal(b->keys, keys, count) ||
            (!unmapped && strchr(b->removed, mode)))
        {
            continue;
        }
        if (b->key_count > count)
        {
            *longer = true;
        }
        else
        {
            *exact = b;
        }
    }
}

static bool normal_keys_run(const Key *keys, s32 count)
{
    Key canonical[KEYMAP_MAX_KEYS] = {0};
    for (s32 i = 0; i < count; i++)
    {
        canonical[i] = normal_canonical_key(keys[i]);
    }
    const Bind *exact;
    bool longer;
    normal_lookup(canonical, count, false, &exact, &longer);
    bool is_digit = count == 1 && !keys[0].mods && keys[0].cp >= '1' && keys[0].cp <= '9';
    return is_digit || (exact && !longer);
}

static const char *normal_default_of(const char *mode, const Key *keys, s32 count)
{
    normal_binds_default();
    for (s32 i = 0; mode && text_list_has("normal visual operator", mode) && i < normal_bind_count; i++)
    {
        const Bind *b = &normal_binds[i];
        bool same = b->key_count == count && strchr(b->modes, mode[0]) && !strchr(b->removed, mode[0]);
        for (s32 k = 0; k < count && same; k++)
        {
            same = key_eq(b->keys[k], normal_canonical_key(key_spelling_denormalize(keys[k])));
        }
        if (same)
        {
            return normal_commands[b->cmd].name;
        }
    }
    return NULL;
}

// a command of NORMAL's, by the keys that ran it (waiting for its character, they are shown; none: a <Plug>)
static void normal_run_keys(s32 cmd, const Key *keys, s32 key_count)
{
    s32 count = normal_state.count;
    if (normal_state.op && normal_state.op_count)
    {
        count = (s32)MIN((s64)MAX(count, 1) * normal_state.op_count, 99999); // (2y3w: six words; capped like one count)
    }
    if (normal_state.op)
    {
        normal_state.op_count = 0;
    }
    normal_state.sequence_count = 0;
    normal_state.count = 0;
    if (normal_commands[cmd].flags & NEEDS_CHAR)
    {
        normal_state.wait_char = cmd;
        memcpy(normal_state.wait_keys, keys, sizeof *keys * (u64)key_count);
        normal_state.wait_key_count = key_count;
        normal_state.count = count; // (kept for when the character comes)
        app.bar_dirty = true;
        return;
    }
    normal_run(cmd, count, 0);
}

static void normal_run_plug(const char *name)
{
    normal_sync();
    s32 cmd = normal_command_by_name(name);
    if (cmd < 0 || !normal_begin())
    {
        return;
    }
    normal_run_keys(cmd, normal_state.wait_keys, 0);
}

static s32 normal_operator_take(void)
{
    s32 op = normal_state.op;
    normal_state.op = OP_NONE;
    normal_state.op_count = 0;
    return op;
}

static void normal_operator_apply(s32 op)
{
    static const s32 commands_of[] = {[OP_NONE] = -1,         [OP_YANK] = A_YANK,           [OP_DELETE] = A_DELETE,
                                      [OP_CHANGE] = A_CHANGE, [OP_SWAP_CASE] = A_SWAP_CASE, [OP_LOWER] = A_LOWER,
                                      [OP_UPPER] = A_UPPER};
    if (op != OP_NONE && normal_selecting() && normal_begin())
    {
        normal_run(commands_of[op], 0, 0);
    }
}

static bool normal_busy(void)
{
    return normal_state.on &&
           (normal_state.count || normal_state.op || normal_state.sequence_count || normal_state.wait_char >= 0);
}

static bool normal_takes_key(Key k)
{
    return normal_state.on && (normal_state.sequence_count || normal_state.wait_char >= 0 ||
                               (normal_state.count && k.cp == '0' && !k.mods));
}

static bool normal_selecting(void)
{
    return normal_state.on && normal_state.vmode != V_NONE;
}

static s32 normal_count_alone(void)
{
    return normal_state.on && !normal_state.op && !normal_state.sequence_count && normal_state.wait_char < 0
               ? normal_state.count
               : 0;
}

static void normal_count_drop(void)
{
    normal_state.count = 0;
    app.bar_dirty = true;
}

static void normal_escape(void)
{
    if (normal_begin())
    {
        normal_run(A_ESCAPE, 0, 0);
    }
}

static s32 normal_pending(Key *seq, s32 max, char *mode)
{
    if (!normal_state.on)
    {
        return 0;
    }
    *mode = normal_mode_now();
    bool waiting = normal_state.wait_char >= 0; // (f, m: the keys that wait for their character)
    s32 n = MIN(waiting ? normal_state.wait_key_count : normal_state.sequence_count, max);
    memcpy(seq, waiting ? normal_state.wait_keys : normal_state.seq, sizeof *seq * (u64)n);
    return n;
}

static bool normal_waits_for_mark(bool *setting)
{
    s32 cmd = normal_state.on ? normal_state.wait_char : -1;
    *setting = cmd == A_MARK;
    return cmd == A_MARK || cmd == M_MARK || cmd == M_MARK_LINE;
}

static void normal_each_binding(char mode, ClueFn fn, void *context)
{
    normal_binds_default();
    for (s32 i = 0; i < normal_bind_count; i++)
    {
        const Bind *b = &normal_binds[i];
        if (strchr(b->modes, mode) && !strchr(b->removed, mode))
        {
            fn(context, b->keys, b->key_count, normal_commands[b->cmd].desc);
        }
    }
}

// NORMAL mode is on the focused pane (it moves with the focus)
static bool normal_leave_pane(void)
{
    bool wheel = normal_state.on && normal_state.by_wheel;
    normal_leave(!wheel); // (the pane left keeps its place: back on it, NORMAL mode is where it was)
    if (wheel)
    { // (scrolled back from TERMINAL mode: that pane only)
        mode_note(MODE_TERMINAL);
    }
    return wheel;
}

static void normal_sync(void)
{
    Pane *f = pane_focused();
    if (app.mode != MODE_NORMAL)
    {
        if (f && f->term && f->normal_kept)
        { // (typed in: NORMAL's place there goes, and the view back to the bottom, where the program writes)
            normal_place_drop(f);
            GhosttyTerminalScrollViewport bottom = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
            ghostty_terminal_scroll_viewport(f->term, bottom);
            f->dirty = f->redraw = true;
        }
        return;
    }
    if (normal_state.on && (!f || f->gen != normal_state.gen))
    {
        if (normal_leave_pane())
        {
            activity_seen(); // (the pane focused now, in TERMINAL mode)
            return;
        }
    }
    if (!normal_state.on && f && f->term)
    {
        normal_enter(false);
    }
}

static bool normal_key(Key k)
{
    if (!normal_state.on)
    {
        return false;
    }
    normal_sync();
    if (!normal_begin())
    {
        return false;
    }
    k = normal_canonical_key(k);
    bool plain = !(k.mods & (MOD_CTRL | MOD_ALT | MOD_SUPER));
    app.bar_dirty = true;
    if (normal_state.wait_char >= 0)
    { // f, t: the character
        s32 cmd = normal_state.wait_char, count = normal_state.count;
        normal_state.wait_char = -1;
        normal_state.count = 0;
        if (plain && k.cp >= ' ' && k.cp != KEY_BACKSPACE && k.cp < 0x110000)
        {
            normal_run(cmd, count, (u32)k.cp);
        }
        else
        {
            normal_state.op = OP_NONE;
        }
        return true;
    }
    if (normal_state.sequence_count == 0 && plain && k.cp >= '0' && k.cp <= '9' && (k.cp != '0' || normal_state.count))
    { // a count
        normal_state.count = MIN(normal_state.count * 10 + (k.cp - '0'), 99999);
        return true;
    }
    normal_state.seq[normal_state.sequence_count++] = k;
    const Bind *exact;
    bool longer;
    bool unmapped = keymap_is_unmapped();
    normal_lookup(normal_state.seq, normal_state.sequence_count, unmapped, &exact, &longer);
    if (exact && !longer)
    {
        normal_run_keys(exact->cmd, exact->keys, exact->key_count);
        return true;
    }
    if (longer && normal_state.sequence_count < NORMAL_MAX_KEYS)
    {
        return true; // (wait for the rest)
    }
    if (!exact && normal_state.sequence_count > 1)
    { // the keys before this one were a binding by themselves?
        normal_state.sequence_count--;
        const Bind *prev;
        bool l2;
        normal_lookup(normal_state.seq, normal_state.sequence_count, unmapped, &prev, &l2);
        if (prev)
        {
            normal_run_keys(prev->cmd, prev->keys, prev->key_count);
            return normal_key(k);
        }
    }
    bool first = normal_state.sequence_count == 1;
    normal_state.sequence_count = 0;
    normal_state.count = 0;
    normal_state.op = OP_NONE;
    // not ours: a key with ctrl or alt may be the keymap's (the leader, alt+hjkl)
    return !(first && !plain);
}

static void normal_wheel(s32 lines)
{
    if (!normal_begin())
    {
        return;
    }
    normal_scroll_by(lines);
    normal_state.follow = normal_state.follow_bottom = false;
    // entered by scrolling back, and scrolled to the bottom again: done
    if (normal_state.by_wheel && !normal_state.vmode && !normal_has_matches() &&
        view_off + view_len >= (u64)normal_rows)
    {
        mode_set(MODE_TERMINAL);
    }
}

static bool normal_on_pane(const Pane *pane)
{
    return normal_state.on && pane && pane->gen == normal_state.gen;
}

static s32 normal_rows_covered(const Pane *pane)
{
    bool typing = normal_on_pane(pane) && normal_state.search_typing;
    return typing ? MIN(MAX(pane->y + pane->h - picker_top(), 0), pane->h - 1) : 0;
}

// The focused pane's program was given a key that may move its cursor (alt+h/j/k/l: Neovim goes to another of its
// windows): if it moves by then, NORMAL mode's cursor goes with it. A Neovim at its edge doesn't move it, and hands the
// focus back: the pane keeps NORMAL's place.
static void normal_follow_answer(f64 until)
{
    if (normal_state.on && !normal_state.vmode)
    {
        normal_state.answer_until = until;
    }
}

// NORMAL mode holds still, as tmux's copy mode: output that arrives (Claude writing its answer) doesn't scroll the
// text from under you, and the cursor stays on its text. libghostty follows output while the view is on the live
// screen, so it goes back. The cursor, the selection's other end and the top of the view are tracked across the
// output (normal_hold), so they stay on their text when old rows go. When the program clears the scrollback (as
// Claude Code does when it draws itself again, and `clear`: the screen and the scrollback together), there are fewer
// rows than before, and the text the cursor was on is gone or blank: it goes back on the program's cursor. So it does
// when the program moves its cursor for a key it was just given (normal_follow_answer).
static void normal_on_output_here(Pane *pane, bool done)
{
    if (!normal_on_pane(pane) || !normal_begin())
    {
        normal_hold_drop();
        return;
    }
    if (!done)
    {
        normal_hold_drop();                                         // (one left by a read that ended early)
        normal_hold.held = view_off + view_len >= (u64)normal_rows; // (in the scrollback, libghostty keeps it there)
        normal_hold.cur = normal_state.cur;
        normal_hold.program = normal_program_cursor();
        normal_hold.rows = normal_rows;
        normal_hold.screen = normal_screen(normal_term);
        normal_hold.cursor = normal_track_point(normal_state.cur);
        normal_hold.history = normal_track_history(&normal_hold.history_y);
        if (normal_state.vmode)
        {
            normal_hold.anchor = normal_track_point(normal_state.anchor);
        }
        if (normal_hold.held)
        {
            normal_hold.top = normal_track_point((Point){0, (s32)view_off});
        }
        return;
    }
    // Just after a reflow with the view at the bottom, the output is the program's redraw for its new size (it can
    // come in the same read as the resize, or the next): shown, as the view stays at the bottom, and a cursor on the
    // program's stays on it. (A reflow in this output let go of the tracked points: normal_resize_begin.)
    bool redraw = normal_reflow.at_bottom_at && time_now_ms() - normal_reflow.at_bottom_at < NORMAL_REDRAW_MS;
    bool changing = normal_edit_on_output();
    bool following = (normal_state.follow && normal_state.follow_output) || normal_state.follow_bottom;
    if (!redraw && !changing && !following)
    {
        normal_state.follow = false; // (the program's cursor moves on; ours stays, but on a change being drawn)
    }
    bool other_screen = normal_screen(normal_term) != normal_hold.screen; // (an editor or a pager began, or ended)
    if (other_screen)
    {
        normal_hold_drop();
        normal_matches_clear();
    }
    bool cursor_tracked = normal_hold.cursor != NULL;
    Point history = {0, normal_hold.history_y}, cur = normal_state.cur, anchor = normal_state.anchor;
    bool had_history = normal_hold.history != NULL, trimmed = normal_track_take(&normal_hold.history, &history);
    if (trimmed && history.y < normal_hold.history_y)
    {
        normal_rows_moved(history.y - normal_hold.history_y);
    }
    else if (had_history && !trimmed)
    {
        normal_matches_clear(); // (what they were on is gone)
    }
    // (fewer rows: the program cleared them, or the oldest went at the limit, and then the text is still there)
    bool cursor_lost = other_screen || (cursor_tracked && (!normal_track_take(&normal_hold.cursor, &normal_state.cur) ||
                                                           (normal_rows < normal_hold.rows && !trimmed)));
    bool answered = time_now_ms() < normal_state.answer_until && !normal_state.vmode &&
                    normal_point_compare(normal_program_cursor(), normal_hold.program) != 0;
    normal_track_take(&normal_hold.anchor, &normal_state.anchor);
    Point top = {0, -1};
    if (normal_track_take(&normal_hold.top, &top) && !redraw && !following && (u64)top.y != view_off)
    {
        normal_scroll_to((u64)top.y); // (its text went: the view stays at the bottom)
    }
    if (normal_state.follow_bottom && !answered)
    {
        normal_cursor_to_bottom();
    }
    else if (cursor_lost || answered)
    { // (the program draws itself again, or answers a key: the view goes with it, as when NORMAL starts, till a key
        // moves the cursor)
        normal_state.answer_until = 0;
        normal_state.follow_bottom = false;
        GhosttyTerminalScrollViewport bottom = {.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM};
        ghostty_terminal_scroll_viewport(normal_term, bottom);
        normal_begin(); // (view_off)
        normal_cursor_to_program();
        normal_state.follow = normal_state.follow_output = !normal_state.vmode;
    }
    else if (following && !normal_state.vmode)
    { // (now, not at the next frame: a key may come before it)
        normal_cursor_to_program();
    }
    normal_clamp(&normal_state.cur);
    normal_clamp(&normal_state.anchor);
    if (cursor_lost || answered)
    {
        normal_show_cursor();
    }
    if (normal_state.vmode && cursor_tracked &&
        (normal_point_compare(normal_state.cur, cur) || normal_point_compare(normal_state.anchor, anchor)))
    {
        normal_update_selection();
    }
    if (normal_rows != normal_hold.rows || normal_point_compare(normal_state.cur, normal_hold.cur) != 0)
    {
        app.bar_dirty = true; // (the bar's line and count)
    }
    normal_hold.held = false;
}

static void normal_on_output(Pane *pane, bool done)
{
    if (!done)
    {
        normal_place_before_output(pane);
    }
    normal_on_output_here(pane, done);
    if (done)
    {
        normal_place_after_output(pane);
    }
}

static void normal_search_start(bool backward)
{
    if (normal_begin())
    {
        normal_search_open(backward);
    }
}
