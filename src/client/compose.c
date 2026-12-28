// Composing the screen: every pane (dimmed without the focus), the bar and the overlays, into
// one frame.

static bool app_title(char *out, u64 n)
{
    if (!app.opt.title || !app_title_dirty)
    {
        return false;
    }
    app_title_dirty = false;
    char t[400], buf[160];
    const char *name = "";
    for (s32 i = 0; i < app.tab_count; i++)
    {
        if (!strcmp(app.tabs[i].id, app.active_tab))
        {
            name = tab_name(&app.tabs[i], buf, sizeof buf);
        }
    }
    char progress[24], before[48] = "";
    activity_tab_progress(app.active_tab, progress, sizeof progress);
    if (*progress)
    {
        snprintf(before, sizeof before, "%s · ", progress); // (first: a window list cuts titles at the end)
    }
    s32 k = activity_attention();
    if (k)
    {
        snprintf(t, sizeof t, "%s● %d · %s · %s", before, k, app.session_label, name);
    }
    else
    {
        snprintf(t, sizeof t, "%s%s · %s", before, app.session_label, name);
    }
    text_drop_controls(t); // (names and programs' titles, and a character cut in half: the host and GTK get text)
    if (!strcmp(t, app.host_title))
    {
        return false;
    }
    copy_text(app.host_title, sizeof app.host_title, t);
    copy_text(out, n, t);
    return true;
}

// how much a pane fades: the ones without the focus, a little, when there's more than one
// on screen and rextty knows the colors the frontend shows (else it'd guess them wrong)
static f64 pane_dim(const Pane *pane)
{
    if (app.opt.window_dim_unfocused <= 0 || !app_theme_known() || pane_count_in_tab() < 2 || app.zoomed)
    {
        return 0;
    }
    return strcmp(pane->block_id, app.focused) != 0 ? app.opt.window_dim_unfocused : 0;
}

// the least contrast of text with its background (minimum_contrast), where rextty knows the colours shown
static f64 pane_contrast(void)
{
    return app_theme_known() ? app.opt.minimum_contrast : 1;
}

// Where the cursor will be when a pane without the focus gets it, in its view (false: not in view): in NORMAL mode, the
// place kept there (normal_place_restore), else the program's cursor (which TERMINAL mode shows only if the program
// does).
static bool pane_cursor_place(Pane *pane, s32 *x, s32 *y)
{
    GhosttyTerminalScrollbar rows = {0};
    ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &rows);
    if (app.mode == MODE_NORMAL && pane->normal_kept && !pane->normal_follow &&
        (pane->normal_bottom || !normal_place_is_lost(pane, rows.total)))
    {
        if (normal_place_in_view(pane, x, y))
        {
            return viewport_to_window(pane, x, y);
        }
        if (rows.offset + rows.len < rows.total)
        {
            return false; // (in the scrollback: NORMAL comes back on the view's nearest row, not the program's)
        }
    }
    GhosttyRenderStateCursor cursor = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
    if (ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR, &cursor) != GHOSTTY_SUCCESS ||
        !cursor.viewport_has_value || (!cursor.visible && app.mode != MODE_NORMAL))
    {
        return false;
    }
    *x = cursor.viewport_x - (cursor.wide_tail && cursor.viewport_x > 0 ? 1 : 0);
    *y = cursor.viewport_y;
    return viewport_to_window(pane, x, y);
}

// The first cell of the mark there (window_cursor_unfocused: the cursor's line, or its cell), false: none. The mark
// moves a moment later, in one step: a REPL sent a line from an editor moves its cursor to the next line, runs, then
// prints its prompt.
static bool pane_cursor_mark(Pane *pane, s32 *x, s32 *y)
{
    if (!app.opt.window_cursor_unfocused || !pane->term || !pane->rs || pane->in_other_tab ||
        !strcmp(pane->block_id, app.focused))
    {
        pane->mark_on = false, pane->mark_moved_at = 0;
        return false;
    }
    bool on = pane_cursor_place(pane, x, y);
    *x = app.opt.window_cursor_unfocused == CURSOR_MARK_LINE ? 0 : *x;
    f64 now = time_now_ms();
    if (pane->mark_on && (!on || *x != pane->mark_x || *y != pane->mark_y) && pane->mark_x < pane->w &&
        pane->mark_y < pane->h && (!pane->mark_moved_at || now - pane->mark_moved_at < MARK_SETTLE_MS))
    {
        pane->mark_moved_at = pane->mark_moved_at ? pane->mark_moved_at : now;
        *x = pane->mark_x, *y = pane->mark_y;
        return true;
    }
    pane->mark_on = on, pane->mark_moved_at = 0;
    pane->mark_x = *x, pane->mark_y = *y;
    return on;
}

static void pane_cursor_paint(Pane *pane)
{
    s32 x, y;
    if (!pane_cursor_mark(pane, &x, &y))
    {
        return;
    }
    u32 color = app_theme_known() ? theme_color(app.theme.cursor) : COLOR_DEFAULT;
    if (app.opt.window_cursor_unfocused == CURSOR_MARK_LINE)
    {
        screen_mark_line(&app.scr, pane, y, color);
    }
    else
    {
        screen_mark_cell(&app.scr, pane, x, y, color);
    }
}

// compose what changed into app.scr; true if anything did. *held: a pane is in
// a synchronized update, or a mark waits to move (compose again soon).
static bool app_compose(bool *held_out)
{
    if (app.hold_until)
    { // (a session just switched to, the help being opened: the old picture until there is something to show)
        const Pane *focused = pane_focused();
        if (((focused && !focused->term) || help_is_loading()) && time_now_ms() < app.hold_until)
        {
            *held_out = false;
            return false;
        }
        app.hold_until = 0;
    }
    normal_sync(); // (NORMAL mode follows the focus)
    normal_place_before_frame();
    for (s32 i = 0; i < app.pane_count; i++) // (the focus moved: the panes that fade or come back)
    {
        Pane *pane = app.panes[i];
        if ((pane_dim(pane) > 0) != pane->dimmed)
        {
            pane->dirty = true;
        }
        s32 x, y, marked_x, marked_y;
        bool wanted = pane_cursor_mark(pane, &x, &y), marked = screen_marked(&app.scr, pane, &marked_x, &marked_y);
        if (wanted != marked || (wanted && (x != marked_x || y != marked_y)))
        {
            pane->dirty = true; // (its cursor came, went or moved without new output: the focus, NORMAL's place)
        }
    }
    link_check();
    char otext[300];
    bool overlay = draw_overlay_wanted(otext, sizeof otext);
    bool toast = toast_wanted();
    if (app.bar_dirty && (overlay || draw_overlay_shown || toast || toast_shown))
    {
        app.layout_dirty = true; // (uncover what it hid)
    }
    if (app.pick.on && app.pick.dirty)
    {
        app.layout_dirty = true; // (it may have shrunk: what was under it too)
    }
    bool full = app.layout_dirty || app.scr.repaint;
    bool any = full || app.bar_dirty || app.borders_dirty;
    bool held = false;
    if (full)
    {
        screen_fill(&app.scr, 0, 0, app.scr.cols, app.scr.rows, COLOR_DEFAULT, COLOR_DEFAULT);
        app.scr.mark_count = 0; // (every pane is drawn whole, where it may not have been)
    }
    bool floats_dirty = false;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        if (pane->w <= 0)
        {
            continue; // (out of sight: another tab's, behind a zoom, minimized)
        }
        viewport_update(pane);
        if (!pane->dirty && !full)
        {
            continue;
        }
        if (!full && pane_is_holding(pane))
        {
            held = true;
            continue;
        }
        if (pane->z)
        { // (floats are drawn whole, over the rest)
            floats_dirty = true;
            continue;
        }
        bool unmarked = screen_unmark(&app.scr, pane); // (what was under its cursor, before it's drawn again)
        bool drawn = screen_draw_pane(&app.scr, pane, full || pane->redraw, pane_dim(pane), pane_contrast());
        if (drawn)
        {
            normal_after_draw(pane);
            link_after_draw(pane);
        }
        if (drawn || unmarked)
        {
            any = true;
            floats_dirty = true;
            pane_cursor_paint(pane);
        }
        pane->dirty = pane->redraw = false;
    }
    if (full || app.borders_dirty)
    {
        draw_dividers(0);
    }
    if (app.float_count && (full || floats_dirty))
    {
        for (s32 f = 0; f < app.float_count; f++)
        {
            draw_frame(&app.floats[f], f + 1);
            for (s32 i = 0; i < app.pane_count; i++)
            {
                Pane *pane = app.panes[i];
                if (pane->z != f + 1)
                {
                    continue;
                }
                screen_unmark(&app.scr, pane);
                screen_draw_pane(&app.scr, pane, true, pane_dim(pane), pane_contrast());
                normal_after_draw(pane);
                link_after_draw(pane);
                pane_cursor_paint(pane);
                pane->dirty = pane->redraw = false;
            }
            draw_dividers(f + 1);
        }
        any = true;
    }
    for (s32 i = 0; i < app.pane_count; i++)
    { // (with this frame's cursor, which wasn't read yet above)
        s32 x, y;
        held |= pane_cursor_mark(app.panes[i], &x, &y) && app.panes[i]->mark_moved_at;
    }
    *held_out = held;
    if (app.pick.on)
    {
        any = true; // the minibuffer, over the bottom rows
    }
    if (!any)
    {
        return false;
    }
    app.cursor_x = app.cursor_y = -1;
    app.scr.cover_w = app.scr.cover_h = 0;
    if (full || app.bar_dirty)
    {
        draw_bar();
    }
    toast = toast || toast_wanted(); // (a function of init.lua that names the tabs may just have failed)
    app.overlay_count = 0;
    link_box_draw();
    draw_sizes();
    if (overlay)
    {
        overlay_draw(otext);
    }
    clue_draw();
    if (toast)
    {
        toast_draw(); // (over the panes: it goes by itself)
    }
    if (app.pick.on)
    {
        picker_help_draw();
        picker_draw(); // (last: nothing is over the minibuffer)
    }
    else
    {
        normal_compose();
    }
    draw_overlay_shown = overlay;
    toast_shown = toast;
    app.layout_dirty = app.bar_dirty = app.borders_dirty = false;
    if (app.switch_shown && pane_focused() && pane_focused()->term)
    { // (a pane whose snapshot hasn't come shows nothing yet)
        view_switch_note("drawn");
    }
    return true;
}
