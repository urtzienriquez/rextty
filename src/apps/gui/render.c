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
    Pane *pane = pane_focused();
    if (!pane || !pane->term || !pane->rs || app_modal() || normal_active())
    {
        return c;
    }
    bool vis = false, has = false, tail = false;
    u16 x = 0, y = 0;
    GhosttyCursorStyle st = GHOSTTY_CURSOR_STYLE_BLOCK;
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VISIBLE, &vis);
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_HAS_VALUE, &has);
    if (!vis || !has)
    {
        return c;
    }
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_X, &x);
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_Y, &y);
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VIEWPORT_WIDE_TAIL, &tail);
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR_VISUAL_STYLE, &st);
    if (tail && x > 0)
    {
        x--;
    }
    c.x = x, c.y = y;
    if (!viewport_to_window(pane, &c.x, &c.y))
    {
        return c;
    }
    c.x += pane->x, c.y += pane->y;
    if (c.x >= app.scr.cols || c.y >= app.scr.rows || screen_covers(&app.scr, c.x, c.y))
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
    if (ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_COLORS, &colors) == GHOSTTY_SUCCESS &&
        colors.cursor_has_value)
    {
        c.color = colors.cursor;
    }
    return c;
}

// The panes without the focus: a hollow box where each one's cursor is (pane_cursor_unfocused), as Ghostty's splits
// show theirs, unless a floating layer in front of the pane or the box over the panes hides that cell
static void gui_pane_cursors_push(void)
{
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        s32 x, y;
        if (!pane_cursor_unfocused(pane, &x, &y))
        {
            continue;
        }
        x += pane->x, y += pane->y;
        // (under the minibuffer, or a box over the panes)
        bool hidden = x >= app.scr.cols || y >= picker_top() || screen_covers(&app.scr, x, y);
        for (s32 f = pane->z; f < app.float_count && !hidden; f++)
        { // (layer f + 1 and those after it are in front)
            const FloatLayer *layer = &app.floats[f];
            hidden = x >= layer->x && x < layer->x + layer->w && y >= layer->y && y < layer->y + layer->h;
        }
        if (hidden)
        {
            continue;
        }
        bool wide = app.scr.cur[(u64)y * (u64)app.scr.cols + (u64)x].width == 2;
        CellText text;
        Row one = {.text = &text, .cap = 1};
        gui_cells_put_glyph(&one, font_deco(DECO_CURSOR_HOLLOW, wide ? 2 : 1), x, y, 0, app.theme.cursor, 255,
                            GLYPH_IS_CURSOR);
        if (one.n)
        {
            gui_frame_push(&text, 1);
        }
    }
}

// ---------------------------------------------------------------------------
// A pane's scrollbar, as Ghostty's: while its view is scrolled back, and a moment after it moved

#define GUI_SCROLLBAR_SHOW_MS 1000.0

static bool gui_scrollbar_of(Pane *pane, GuiScrollbar *bar)
{
    const Metrics *m = font_metrics();
    *bar = (GuiScrollbar){0};
    if (!app.opt.scrollbar || !pane->term || pane->in_other_tab || pane->w < 2 || pane->h < 2 ||
        ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar->rows) != GHOSTTY_SUCCESS ||
        bar->rows.total <= bar->rows.len)
    {
        return false;
    }
    f64 now = time_now_ms();
    if (bar->rows.offset != pane->view_offset_seen)
    {
        pane->view_offset_seen = bar->rows.offset, pane->view_moved_at = now;
    }
    bool at_bottom = bar->rows.offset + bar->rows.len >= bar->rows.total;
    if (at_bottom && now >= pane->view_moved_at + GUI_SCROLLBAR_SHOW_MS)
    {
        return false;
    }
    bar->w = MAX(m->cell_w * 2 / 5, 3);
    bar->x = (pane->x + pane->w) * m->cell_w - bar->w - 1;
    bar->track_y = pane->y * m->cell_h, bar->track_h = pane->h * m->cell_h;
    f64 total = (f64)bar->rows.total;
    bar->thumb_h = MAX((s32)(bar->track_h * (f64)bar->rows.len / total), m->cell_h);
    bar->thumb_y = bar->track_y +
                   (s32)((bar->track_h - bar->thumb_h) * (f64)bar->rows.offset / MAX(total - (f64)bar->rows.len, 1));
    return true;
}

// a frame that was waited for (timer: the field of gui that holds this timer)
static gboolean gui_on_frame_timer(gpointer timer)
{
    *(guint *)timer = 0;
    gui_queue_render();
    return G_SOURCE_REMOVE;
}

// Before a frame: with many colours kept (the theme changed some times), those in use are made again. Not during it,
// when its rectangles name them.
static void gui_color_textures_trim(void)
{
    if (gui.color_tex_count <= (s32)array_count(gui.color_tex) / 2)
    {
        return;
    }
    for (s32 i = 0; i < gui.color_tex_count; i++)
    {
        gl_image_delete(gui.color_tex[i]);
    }
    gui.color_tex_count = 0;
}

// a texture of one pixel of this colour (RGBA, as the frame's bytes), kept for the next frames (0: none)
static u32 gui_color_texture(u32 rgba)
{
    for (s32 i = 0; i < gui.color_tex_count; i++)
    {
        if (gui.color_of_tex[i] == rgba)
        {
            return gui.color_tex[i];
        }
    }
    if (gui.color_tex_count == (s32)array_count(gui.color_tex))
    {
        return 0; // (gui_color_textures_trim leaves half of them for a frame: more than it has colours)
    }
    u32 tex = gl_image_texture((const u8 *)&rgba, 1, 1);
    if (tex)
    {
        gui.color_tex[gui.color_tex_count] = tex, gui.color_of_tex[gui.color_tex_count++] = rgba;
    }
    return tex;
}

// one of rextty's colours (COLOR_RGB) with an alpha, as the frame's bytes
static u32 gui_option_rgba(u32 color, u8 alpha)
{
    return (color >> 16 & 0xFF) | (color & 0xFF00) | (color & 0xFF) << 16 | (u32)alpha << 24;
}

// a rectangle of one colour into the frame, over the text (x, y: pixels from the grid's top-left); NULL if none
static GlImage *gui_rect_push(u32 rgba, s32 x, s32 y, s32 w, s32 h)
{
    u32 tex = gui_color_texture(rgba);
    if (!tex || w <= 0 || h <= 0)
    {
        return NULL;
    }
    GlImage *image = arena_array_push(gui.arena, gui_frame_images, frame_image_count, frame_image_capacity);
    *image = (GlImage){
        .tex = tex,
        .tex_w = 1,
        .tex_h = 1,
        .x = x,
        .y = y,
        .w = w,
        .h = h,
        .sw = 1,
        .sh = 1,
        .clip_x = x,
        .clip_y = y,
        .clip_w = w,
        .clip_h = h,
        .above_text = true,
    };
    return image;
}

// the shown panes' scrollbars into the frame, over the text
static void gui_scrollbars_build(void)
{
    u32 color = gui_cells_pack(app.theme.foreground, 0x60); // (the text's colour, faint)
    const Metrics *m = font_metrics();
    f64 next = 0;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        GuiScrollbar bar;
        if (!gui_scrollbar_of(pane, &bar))
        {
            continue;
        }
        // (only what is drawn is cut, as an image is: by the floats and boxes over the pane, and the minibuffer)
        PaneImage place = {.ox = (u32)(bar.x - pane->x * m->cell_w),
                           .oy = (u32)(bar.thumb_y - bar.track_y),
                           .w = (u32)bar.w,
                           .h = (u32)bar.thumb_h};
        ImageRect pieces[IMAGE_PIECES_MAX];
        s32 piece_count = pane_image_pieces(pane, &place, picker_top(), m->cell_w, m->cell_h, pieces);
        for (s32 j = 0; j < piece_count; j++)
        {
            gui_rect_push(color, pane->x * m->cell_w + (s32)pieces[j].x0, pane->y * m->cell_h + (s32)pieces[j].y0,
                          (s32)(pieces[j].x1 - pieces[j].x0), (s32)(pieces[j].y1 - pieces[j].y0));
        }
        if (bar.rows.offset + bar.rows.len >= bar.rows.total)
        {
            f64 at = pane->view_moved_at + GUI_SCROLLBAR_SHOW_MS;
            next = next ? MIN(next, at) : at;
        }
    }
    if (next && !gui.scrollbar_timer)
    { // (a frame then, to take it away)
        gui.scrollbar_timer =
            g_timeout_add((guint)MAX(next - time_now_ms(), 0) + 1, gui_on_frame_timer, &gui.scrollbar_timer);
    }
}

#define GUI_PROGRESS_PERIOD_MS 1600.0 // (a busy bar's segment goes across and back in this long)
#define GUI_PROGRESS_FRAME_MS 33      // (its frames: smooth enough for something that slides slowly)

// A tab's program's progress (|progress|), as the tab filling with its colour under the text (draw_tab_progress gives
// a pill's round ends the same tint), from the left as far as the program is; busy without saying how far, a part of
// the fill slides across and back.
static void gui_progress_build(void)
{
    if (!app.opt.bar)
    {
        return;
    }
    const Metrics *m = font_metrics();
    const Options *o = &app.opt;
    s32 row = o->bar == 1 ? 0 : app.scr.rows - 1;
    bool moving = false;
    for (s32 i = 0; i < app.bar_tab_count; i++)
    {
        ProgressState state = app.tab_progress_state[i];
        s32 percent = app.tab_progress[i];
        if (state == PROGRESS_NONE || row < 0 || row >= picker_top()) // (a bar at the bottom: under the minibuffer)
        {
            continue;
        }
        // the tab's flat part: inside a pill's round ends (they are tinted as cells), else all of it
        s32 first = app.tab_x[i], last = app.tab_x[i] + app.tab_w[i] - 1;
        const ScreenCell *cells = &app.scr.cur[(u64)row * (u64)app.scr.cols];
        if (first < app.scr.cols && !strcmp(cells[first].text, DRAW_PILL_LEFT))
        {
            first++;
        }
        if (last >= 0 && last < app.scr.cols && !strcmp(cells[last].text, DRAW_PILL_RIGHT))
        {
            last--;
        }
        s32 x = first * m->cell_w, w = (last - first + 1) * m->cell_w, y = row * m->cell_h, h = m->cell_h;
        if (w <= 0)
        {
            continue;
        }
        u32 color = state == PROGRESS_ERROR ? o->c_error : state == PROGRESS_PAUSE ? o->c_warn : o->c_match;
        bool busy = state == PROGRESS_INDETERMINATE || (percent < 0 && state != PROGRESS_ERROR);
        // the tab's own colour with the tint, mixed as the round ends' (blending here would light it differently)
        u32 under = first < app.scr.cols ? cells[first].bg : COLOR_DEFAULT;
        u32 mixed = color_mix(under, color, DRAW_PROGRESS_TINT);
        u32 rgba =
            (mixed >> 24) == 2 ? gui_option_rgba(mixed, 0xFF) : gui_option_rgba(color, (u8)(DRAW_PROGRESS_TINT * 255));
        GlImage *fill = NULL;
        if (busy)
        {
            f64 phase = fmod(time_now_ms() / GUI_PROGRESS_PERIOD_MS, 1.0);
            f64 across = phase < 0.5 ? phase * 2 : 2 - phase * 2; // (there and back)
            across = across * across * (3 - 2 * across);          // (easing at the ends)
            s32 segment = MAX(w * 3 / 10, m->cell_w);
            fill = gui_rect_push(rgba, x + (s32)((w - segment) * across), y, segment, h);
            moving = true;
        }
        else
        {
            s32 filled = percent < 0 ? w : w * percent / 100;
            fill = gui_rect_push(rgba, x, y, filled, h);
        }
        if (fill)
        {
            fill->above_text = false; // (under the tab's name: it stays as it reads)
        }
    }
    if (moving && !gui.progress_timer)
    {
        gui.progress_timer = g_timeout_add(GUI_PROGRESS_FRAME_MS, gui_on_frame_timer, &gui.progress_timer);
    }
}

static gboolean gui_on_render(GtkGLArea *area, GdkGLContext *ctx, gpointer user_data)
{
    if (!gui.gl_ok)
    {
        return TRUE;
    }
    static Frame f; // (the last one drawn)
    if (font_is_full())
    { // (between frames: the rows built hold their glyphs' places in the atlas)
        gui_load_font();
        f = (Frame){0};
    }
    const Metrics *m = font_metrics();
    f64 t0 = time_now_ms();
    f64 switch_at = app.switch_shown ? app.switch_at : 0; // (composing the frame that shows a change ends its timing)
    bool held = false;
    if (gui.started)
    {
        app_compose(&held);
    }
    if (app.hold_until && f.width == gui.width && f.height == gui.height && f.cell_w == m->cell_w &&
        f.cell_h == m->cell_h && f.cols == app.scr.cols && f.rows == app.scr.rows)
    { // (the picture stays for now: nor the cursor, scroll bars or images of what comes)
        gl_draw(&f);
        return TRUE;
    }
    f64 composed_at = time_now_ms();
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
    gui_pane_cursors_push();
    s32 pad_left, pad_top;
    gui_grid_padding(&pad_left, &pad_top);
    GhosttyColorRgb ctext = app.theme.has_cursor_text ? app.theme.cursor_text : app.theme.background;
    gui_color_textures_trim();
    gui_images_build(m->cell_w, m->cell_h);
    gui_scrollbars_build();
    gui_progress_build();
    f = (Frame){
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
    f64 built_at = time_now_ms();
    gl_draw(&f);
    if (switch_at && !app.switch_at)
    { // (a pane, tab or session change: its frame's cost, before the GPU)
        f64 now = time_now_ms();
        LOG("switch: frame +%.1fms, %.2f ms to make, %d glyphs (compose %.2f, rows %.2f, GL %.2f)", now - switch_at,
            now - t0, gui.frame_count, composed_at - t0, built_at - composed_at, now - built_at);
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
        gui.hold_timer = g_timeout_add(8, gui_on_frame_timer, &gui.hold_timer);
    }
    return TRUE;
}
