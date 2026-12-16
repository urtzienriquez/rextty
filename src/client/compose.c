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
    s32 k = activity_attention();
    if (k)
    {
        snprintf(t, sizeof t, "● %d · %s · %s", k, app.session_label, name);
    }
    else
    {
        snprintf(t, sizeof t, "%s · %s", app.session_label, name);
    }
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
static f64 pane_dim(const Pane *p)
{
    if (app.opt.pane_dim_unfocused <= 0 || !app_theme_known() || pane_count_in_tab() < 2 || app.zoomed)
    {
        return 0;
    }
    return strcmp(p->block_id, app.focused) != 0 ? app.opt.pane_dim_unfocused : 0;
}

// compose what changed into app.scr; true if anything did. *held: a pane is in
// a synchronized update (compose again soon).
static bool app_compose(bool *held_out)
{
    normal_sync();                           // (NORMAL mode follows the focus)
    for (s32 i = 0; i < app.pane_count; i++) // (the focus moved: the panes that fade or come back)
    {
        if ((pane_dim(app.panes[i]) > 0) != app.panes[i]->dimmed)
        {
            app.panes[i]->dirty = true;
        }
    }
    char otext[300];
    bool oerr;
    bool overlay = draw_overlay_wanted(otext, sizeof otext, &oerr);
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
    bool any = full || app.bar_dirty;
    bool held = false;
    if (full)
    {
        screen_fill(&app.scr, 0, 0, app.scr.cols, app.scr.rows, COLOR_DEFAULT, COLOR_DEFAULT);
    }
    bool floats_dirty = false;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *p = app.panes[i];
        if (!p->dirty && !full)
        {
            continue;
        }
        if (!full && pane_is_holding(p))
        {
            held = true;
            continue;
        }
        if (p->z && !full)
        { // (floats are drawn whole, over the rest)
            floats_dirty = true;
            continue;
        }
        if (p->z)
        {
            continue;
        }
        if (screen_draw_pane(&app.scr, p, full || p->redraw, pane_dim(p)))
        {
            any = true;
            floats_dirty = true;
            normal_after_draw(p);
        }
        p->dirty = p->redraw = false;
    }
    if (full)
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
                Pane *p = app.panes[i];
                if (p->z != f + 1)
                {
                    continue;
                }
                screen_draw_pane(&app.scr, p, true, pane_dim(p));
                normal_after_draw(p);
                p->dirty = p->redraw = false;
            }
            draw_dividers(f + 1);
        }
        any = true;
    }
    if (held_out)
    {
        *held_out = held;
    }
    if (app.pick.on)
    {
        any = true; // the minibuffer, over the bottom rows
    }
    if (!any)
    {
        return false;
    }
    app.cursor_x = app.cursor_y = -1;
    if (full || app.bar_dirty)
    {
        draw_bar();
    }
    if (overlay)
    {
        overlay_draw(otext, oerr);
    }
    if (app.pick.on)
    {
        picker_draw();
    }
    else
    {
        normal_compose();
    }
    app.overlay_count = 0;
    clue_draw();
    if (toast)
    {
        toast_draw(); // (over everything: it goes by itself)
    }
    draw_overlay_shown = overlay;
    toast_shown = toast;
    app.layout_dirty = app.bar_dirty = false;
    if (app.switch_shown)
    {
        view_switch_note("drawn");
    }
    return true;
}
