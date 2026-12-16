// A frame of the window: the cells built from the screen, the cursor, the images, drawn with GL (on GTK's frame
// clock: gui_on_render).

static void gui_grid_padding(s32 *left, s32 *top)
{
    const Metrics *m = font_metrics();
    *left = MAX(0, (gui.width - app.scr.cols * m->cell_w) / 2);
    *top = MIN(MAX(0, (gui.height - app.scr.rows * m->cell_h) / 2), m->cell_w / 2);
}

static void gui_frame_push(const CellText *t, s32 n)
{
    if (n <= 0)
    {
        return;
    }
    if (gui.frame_count + n > gui.frame_capacity)
    { // (a bigger list in the window's arena: the frame only grows with the window)
        gui.frame_capacity = MAX(gui.frame_capacity * 2, gui.frame_count + n + 256);
        CellText *grown = arena_push_array(gui.arena, CellText, gui.frame_capacity);
        if (gui.frame_count)
        {
            memcpy(grown, gui.frame, (u64)gui.frame_count * sizeof *grown);
        }
        gui.frame = grown;
    }
    memcpy(gui.frame + gui.frame_count, t, (u64)n * sizeof *t);
    gui.frame_count += n;
}

static void gui_cache_resize(s32 cols, s32 rows)
{
    arena_release(gui.grid_arena);
    gui.grid_arena = arena_create(64 * 1024);
    gui.row_cache = arena_push_array(gui.grid_arena, Row, rows);
    gui.built = arena_push_array(gui.grid_arena, ScreenCell, (u64)cols * (u64)rows);
    gui.row_ok = arena_push_array(gui.grid_arena, bool, rows);
    gui.bg = arena_push_array(gui.grid_arena, u32, (u64)cols * (u64)rows);
    gui.cols = cols, gui.rows = rows;
}

// the cursor to draw: the minibuffer's or the prompt's, else the focused pane's
typedef struct
{
    bool on;
    s32 x, y, kind;
    bool wide;
    GhosttyColorRgb color;
} Cursor;

static Cursor gui_find_cursor(void)
{
    Cursor c = {.color = app.theme.cursor};
    if (app.cursor_x >= 0 && app.cursor_x < app.scr.cols && app.cursor_y < app.scr.rows)
    {
        c.on = true, c.x = app.cursor_x, c.y = app.cursor_y;
        if (app.cursor_block)
        { // NORMAL mode's
            c.kind = gui.focused ? DECO_CURSOR_BLOCK : DECO_CURSOR_HOLLOW;
            c.wide = app.scr.cur[(u64)c.y * (u64)app.scr.cols + (u64)c.x].width == 2;
        }
        else
        { // the minibuffer's
            c.kind = gui.focused ? DECO_CURSOR_BAR : DECO_CURSOR_HOLLOW;
            c.color = app.theme.foreground;
        }
        return c;
    }
    Pane *p = pane_focused();
    if (!p || !p->term || !p->rs || app_modal() || normal_active())
    {
        return c;
    }
    bool vis = false, has = false, tail = false;
    u16 x = 0, y = 0;
    GhosttyCursorStyle st = GHOSTTY_CURSOR_STYLE_BLOCK;
    ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VISIBLE, &vis);
    ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_HAS_VALUE, &has);
    if (!vis || !has)
    {
        return c;
    }
    ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_X, &x);
    ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_Y, &y);
    ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_WIDE_TAIL, &tail);
    ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VISUAL_STYLE, &st);
    if (tail && x > 0)
    {
        x--;
    }
    if (x >= p->w || y >= p->h)
    {
        return c;
    }
    c.x = p->x + x, c.y = p->y + y;
    if (c.x >= app.scr.cols || c.y >= app.scr.rows)
    {
        return c;
    }
    c.on = true;
    c.wide = app.scr.cur[(u64)c.y * (u64)app.scr.cols + (u64)c.x].width == 2;
    c.kind = !gui.focused                              ? DECO_CURSOR_HOLLOW
             : st == GHOSTTY_CURSOR_STYLE_BAR          ? DECO_CURSOR_BAR
             : st == GHOSTTY_CURSOR_STYLE_UNDERLINE    ? DECO_CURSOR_UNDERLINE
             : st == GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW ? DECO_CURSOR_HOLLOW
                                                       : DECO_CURSOR_BLOCK;
    GhosttyRenderStateColors colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    if (ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_COLORS, &colors) == GHOSTTY_SUCCESS &&
        colors.cursor_has_value)
    {
        c.color = colors.cursor;
    }
    return c;
}

static gboolean gui_on_hold_timer(gpointer user_data)
{
    gui.hold_timer = 0;
    gui_queue_render();
    return G_SOURCE_REMOVE;
}

static gboolean gui_on_render(GtkGLArea *area, GdkGLContext *ctx, gpointer user_data)
{
    if (!gui.gl_ok)
    {
        return TRUE;
    }
    const Metrics *m = font_metrics();
    f64 t0 = time_now_ms();
    bool held = false;
    if (gui.started)
    {
        app_compose(&held);
    }
    app.scr.repaint = false;
    char title[400];
    if (gui.started && app_title(title, sizeof title))
    {
        gtk_window_set_title(GTK_WINDOW(gui.win), title);
    }
    s32 cols = app.scr.cols, rows = app.scr.rows;
    if (cols != gui.cols || rows != gui.rows)
    {
        gui_cache_resize(cols, rows);
    }
    Cursor cur = gui_find_cursor();
    s32 ccol = cur.on ? cur.x : -1, crow = cur.on ? cur.y : -1;
    if (ccol != gui.built_cursor_x || crow != gui.built_cursor_y)
    { // (its cell is shaped apart)
        if (gui.built_cursor_y >= 0 && gui.built_cursor_y < rows)
        {
            gui.row_ok[gui.built_cursor_y] = false;
        }
        if (crow >= 0)
        {
            gui.row_ok[crow] = false;
        }
        gui.built_cursor_x = ccol, gui.built_cursor_y = crow;
    }
    gui_cells_reuse_moved(crow);
    u64 rowbytes = (u64)cols * sizeof(ScreenCell);
    for (s32 y = 0; y < rows; y++)
    {
        const ScreenCell *now = &app.scr.cur[(u64)y * (u64)cols];
        ScreenCell *was = &gui.built[(u64)y * (u64)cols];
        if (gui.row_ok[y] && !memcmp(now, was, rowbytes))
        {
            continue;
        }
        gui_cells_build_row(y, y == crow ? ccol : -1, &gui.row_cache[y]);
        memcpy(was, now, rowbytes);
        gui.row_ok[y] = true;
    }
    // the frame: a block cursor under the text, other cursors on top
    gui.frame_count = 0;
    CellText ct;
    bool block = cur.on && cur.kind == DECO_CURSOR_BLOCK;
    if (cur.on)
    {
        Row tmp = {.text = &ct, .cap = 1};
        gui_cells_put_glyph(&tmp, font_deco(cur.kind, cur.wide ? 2 : 1), cur.x, cur.y, 0, cur.color, 255,
                            GLYPH_IS_CURSOR);
        if (!tmp.n)
        {
            cur.on = false;
        }
    }
    if (cur.on && block)
    {
        gui_frame_push(&ct, 1);
    }
    for (s32 y = 0; y < rows; y++)
    {
        gui_frame_push(gui.row_cache[y].text, gui.row_cache[y].n);
    }
    if (cur.on && !block)
    {
        gui_frame_push(&ct, 1);
    }
    s32 pad_left, pad_top;
    gui_grid_padding(&pad_left, &pad_top);
    GhosttyColorRgb ctext = app.theme.has_cursor_text ? app.theme.cursor_text : app.theme.background;
    gui_images_build(m->cell_w, m->cell_h);
    Frame f = {
        .width = gui.width,
        .height = gui.height,
        .cols = cols,
        .rows = rows,
        .cell_w = m->cell_w,
        .cell_h = m->cell_h,
        .pad_top = pad_top,
        .pad_left = pad_left,
        .bg = gui.bg,
        .default_bg = gui_cells_pack(app.theme.background, 255),
        .text = gui.frame,
        .text_count = gui.frame_count,
        .cursor_col = cur.on && block ? cur.x : -1,
        .cursor_row = cur.on && block ? cur.y : -1,
        .cursor_wide = cur.wide,
        .cursor_text = gui_cells_pack(ctext, 255),
        .images = gui_frame_images,
        .image_count = frame_image_count,
    };
    gl_draw(&f);
    if (app.switch_at && time_now_ms() - app.switch_at < 3000)
    { // (a pane or tab change: each frame's cost, before the GPU)
        LOG("switch: frame +%.0fms, %.1f ms to make, %d glyphs", time_now_ms() - app.switch_at, time_now_ms() - t0,
            gui.frame_count);
    }
    static bool stats_checked, stats;
    static s32 frames;
    static f64 total, worst;
    if (!stats_checked)
    {
        stats_checked = true, stats = getenv("REXTTY_STATS") != NULL;
    }
    if (stats)
    { // (opt-in: how long a frame takes us, before the GPU)
        f64 dt = time_now_ms() - t0;
        total += dt, worst = MAX(worst, dt);
        if (++frames == 120)
        {
            LOG("stats: 120 frames, %.3f ms average, %.3f ms worst, %d glyphs in the last", total / frames, worst,
                gui.frame_count);
            frames = 0, total = worst = 0;
        }
    }
    if (held && !gui.hold_timer)
    {
        gui.hold_timer = g_timeout_add(8, gui_on_hold_timer, NULL);
    }
    return TRUE;
}
