// The screen: a grid of cells composed from the panes and the bar, written to the host as the difference from what
// it shows already.

static const ScreenCell screen_blank_cell = {.width = 1};

static void screen_resize(Screen *s, s32 cols, s32 rows)
{
    arena_release(s->arena);
    s->cols = cols;
    s->rows = rows;
    u64 n = (u64)cols * (u64)rows;
    s->arena = arena_create(2 * n * sizeof *s->cur + 256);
    s->cur = arena_push_array(s->arena, ScreenCell, n);
    s->prev = arena_push_array(s->arena, ScreenCell, n);
    for (u64 i = 0; i < n; i++)
    {
        s->cur[i] = s->prev[i] = screen_blank_cell;
    }
    s->marks = NULL; // (they were in the arena; every cell is drawn again)
    s->mark_count = s->mark_capacity = 0;
    s->repaint = true;
}

static void screen_free(Screen *s)
{
    arena_release(s->arena);
    *s = (Screen){0};
}

static bool screen_covers(const Screen *s, s32 x, s32 y)
{
    return x >= s->cover_x && x < s->cover_x + s->cover_w && y >= s->cover_y && y < s->cover_y + s->cover_h;
}

static ScreenCell *screen_at(Screen *s, s32 x, s32 y)
{
    return &s->cur[(u64)y * (u64)s->cols + (u64)x];
}

static u32 screen_style_color(GhosttyStyleColor c)
{
    if (c.tag == GHOSTTY_STYLE_COLOR_PALETTE)
    {
        return COLOR_PALETTE(c.value.palette);
    }
    if (c.tag == GHOSTTY_STYLE_COLOR_RGB)
    {
        return COLOR_RGB(c.value.rgb.r, c.value.rgb.g, c.value.rgb.b);
    }
    return COLOR_DEFAULT;
}

// A cell's one codepoint as UTF-8; none for a control character. No program can print one into a cell, but a pane's
// snapshot comes from the server as it is: one on another machine could send the host terminal an escape sequence.
static void screen_put_codepoint(ScreenCell *c, u32 cp)
{
    bool shown = cp >= 0x20 && !(cp >= 0x7F && cp < 0xA0);
    c->len = shown ? (u8)utf8_encode(cp, c->text) : 0;
}

// a cell's grapheme cluster as UTF-8 (one too long for the cell, or with a control character in it, keeps its first
// codepoint)
static void screen_read_graphemes(GhosttyRenderStateRowCells cells, GhosttyCell raw, ScreenCell *c)
{
    GhosttyBuffer b = {(u8 *)c->text, sizeof c->text, 0};
    GhosttyResult r = ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8, &b);
    bool whole = r == GHOSTTY_SUCCESS;
    for (u64 i = 0; whole && i < b.len; i += (u64)utf8_len((u8)c->text[i]))
    {
        whole = !text_is_control(c->text + i);
    }
    if (whole)
    {
        c->len = (u8)b.len;
    }
    else
    {
        u32 cp = 0;
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
        screen_put_codepoint(c, cp);
    }
    memset(c->text + c->len, 0, sizeof c->text - c->len); // (rows are compared and hashed whole)
}

static void screen_read_cell(GhosttyRenderStateRowCells cells, ScreenCell *c)
{
    *c = screen_blank_cell;
    GhosttyCell raw = 0;
    ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw);
    GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
    bool styled = false;
    ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_HAS_STYLING, &styled);
    if (styled)
    {
        GhosttyStyle st;
        if (ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE, &st) ==
            GHOSTTY_SUCCESS)
        {
            c->fg = screen_style_color(st.fg_color);
            c->bg = screen_style_color(st.bg_color);
            c->ul = screen_style_color(st.underline_color);
            c->attrs = st.flags;
        }
    }
    bool selected = false;
    ghostty_render_state_row_cells_get(cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_SELECTED, &selected);
    if (selected)
    {
        c->attrs |= SCELL_SELECTED;
    }
    if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL)
    {
        c->width = 0;
        return;
    }
    GhosttyCellContentTag tag = GHOSTTY_CELL_CONTENT_CODEPOINT;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_CONTENT_TAG, &tag);
    if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_PALETTE)
    { // (a cell with only a background)
        GhosttyColorPaletteIndex i = 0;
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_COLOR_PALETTE, &i);
        c->bg = COLOR_PALETTE(i);
        return;
    }
    if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_RGB)
    {
        GhosttyColorRgb rgb = {0};
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_COLOR_RGB, &rgb);
        c->bg = COLOR_RGB(rgb.r, rgb.g, rgb.b);
        return;
    }
    if (wide == GHOSTTY_CELL_WIDE_SPACER_HEAD)
    {
        return;
    }
    if (tag == GHOSTTY_CELL_CONTENT_CODEPOINT)
    { // (most cells: one codepoint, encoded here; asking for the cell's graphemes costs a lookup each)
        u32 cp = 0;
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_CODEPOINT, &cp);
        screen_put_codepoint(c, cp);
    }
    else
    {
        screen_read_graphemes(cells, raw, c);
    }
    if (wide == GHOSTTY_CELL_WIDE_WIDE)
    {
        c->width = 2;
    }
}

// a color as the pane shows it (its own palette and default colors)
static GhosttyColorRgb screen_resolve(u32 c, GhosttyColorRgb def, const GhosttyRenderStateColors *k)
{
    if ((c >> 24) == 1)
    {
        return k->palette[c & 0xFF];
    }
    if ((c >> 24) == 2)
    {
        return (GhosttyColorRgb){(u8)(c >> 16), (u8)(c >> 8), (u8)c};
    }
    return def;
}

static u32 screen_fade(GhosttyColorRgb a, GhosttyColorRgb b, f64 t)
{ // a, with t of b
    return COLOR_RGB((s32)(a.r + (b.r - a.r) * t + 0.5), (s32)(a.g + (b.g - a.g) * t + 0.5),
                     (s32)(a.b + (b.b - a.b) * t + 0.5));
}

static const GhosttyColorRgb screen_black = {0, 0, 0};

// an unfocused pane's cell: its text a little toward its background, and its background, the default one too, a
// little toward black (darker reads as dimmed on a light theme and a dark one; lighter would look highlighted)
static void screen_dim_cell(ScreenCell *c, const GhosttyRenderStateColors *k, f64 t)
{
    GhosttyColorRgb bg = screen_resolve(c->bg, k->background, k);
    GhosttyColorRgb fg = screen_resolve(c->fg, k->foreground, k);
    c->fg = screen_fade(fg, bg, t);
    if (c->ul)
    {
        c->ul = screen_fade(screen_resolve(c->ul, fg, k), bg, t);
    }
    c->bg = screen_fade(bg, screen_black, t);
}

// WCAG's relative luminance and contrast ratio (1 to 21), as Ghostty's minimum-contrast reads them
static f64 screen_luminance(GhosttyColorRgb c)
{
    f64 channel[3] = {c.r / 255.0, c.g / 255.0, c.b / 255.0};
    for (s32 i = 0; i < 3; i++)
    {
        channel[i] = channel[i] <= 0.04045 ? channel[i] / 12.92 : pow((channel[i] + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * channel[0] + 0.7152 * channel[1] + 0.0722 * channel[2];
}

static f64 screen_contrast(f64 a, f64 b)
{
    return (MAX(a, b) + 0.05) / (MIN(a, b) + 0.05);
}

// Text that can hardly be read on its background (less than ratio) is moved toward white or black, whichever reads
// better there, as little as reaches the ratio: its hue mostly stays (Ghostty's goes all the way to black or white).
static void screen_contrast_cell(ScreenCell *c, const GhosttyRenderStateColors *k, f64 ratio)
{
    if (!c->len || (c->attrs & GHOSTTY_STYLE_FLAG_INVISIBLE))
    {
        return; // (a blank: no text to read)
    }
    bool inverse = c->attrs & GHOSTTY_STYLE_FLAG_INVERSE;
    GhosttyColorRgb fg = screen_resolve(inverse ? c->bg : c->fg, inverse ? k->background : k->foreground, k);
    GhosttyColorRgb bg = screen_resolve(inverse ? c->fg : c->bg, inverse ? k->foreground : k->background, k);
    f64 bg_luminance = screen_luminance(bg);
    if (screen_contrast(screen_luminance(fg), bg_luminance) >= ratio)
    {
        return;
    }
    static const GhosttyColorRgb white = {255, 255, 255};
    GhosttyColorRgb toward = screen_contrast(1, bg_luminance) > screen_contrast(0, bg_luminance) ? white : screen_black;
    f64 low = 0, high = 1;
    for (s32 i = 0; i < 10; i++)
    { // (the least mix that reaches the ratio: luminance only grows toward white and falls toward black)
        f64 mid = (low + high) / 2;
        u32 mixed = screen_fade(fg, toward, mid);
        GhosttyColorRgb m = {(u8)(mixed >> 16), (u8)(mixed >> 8), (u8)mixed};
        if (screen_contrast(screen_luminance(m), bg_luminance) >= ratio)
        {
            high = mid;
        }
        else
        {
            low = mid;
        }
    }
    u32 color = screen_fade(fg, toward, high);
    if (inverse)
    {
        c->bg = color; // (the text's colour, drawn from the background's place)
    }
    else
    {
        c->fg = color;
    }
}

// a cell of a pane, to be changed for a mark (NULL: off the screen)
static ScreenCell *screen_mark_take(Screen *s, const Pane *pane, s32 x, s32 y)
{
    s32 column = pane->x + x, row = pane->y + y;
    if (column < 0 || row < 0 || column >= s->cols || row >= s->rows || x >= pane->w)
    {
        return NULL;
    }
    ScreenCell *cell = &s->cur[(u64)row * (u64)s->cols + (u64)column];
    *arena_array_push(s->arena, s->marks, s->mark_count, s->mark_capacity) = (ScreenMark){pane->gen, x, y, cell, *cell};
    return cell;
}

static void screen_mark_line(Screen *s, const Pane *pane, s32 y, u32 color)
{
    screen_unmark(s, pane);
    for (s32 x = 0; x < pane->w; x++)
    {
        ScreenCell *cell = screen_mark_take(s, pane, x, y);
        if (cell)
        {
            cell->attrs = (u16)((cell->attrs & ~GHOSTTY_STYLE_UNDERLINE_MASK) |
                                (GHOSTTY_SGR_UNDERLINE_DASHED << GHOSTTY_STYLE_UNDERLINE_SHIFT));
            cell->ul = color;
        }
    }
}

static void screen_mark_cell(Screen *s, const Pane *pane, s32 x, s32 y, u32 color)
{
    screen_unmark(s, pane);
    ScreenCell *cell = screen_mark_take(s, pane, x, y);
    if (cell && frontend_draws_pixels())
    {
        cell->attrs |= SCELL_CURSOR;
    }
    else if (cell)
    {
        cell->attrs = (u16)((cell->attrs & ~GHOSTTY_STYLE_UNDERLINE_MASK) |
                            (GHOSTTY_SGR_UNDERLINE_SINGLE << GHOSTTY_STYLE_UNDERLINE_SHIFT));
        cell->ul = color;
    }
}

static bool screen_unmark(Screen *s, const Pane *pane)
{
    s32 kept = 0;
    for (s32 i = 0; i < s->mark_count; i++)
    {
        ScreenMark mark = s->marks[i];
        if (mark.pane_gen == pane->gen)
        {
            *mark.cell = mark.under;
        }
        else
        {
            s->marks[kept++] = mark;
        }
    }
    bool any = kept < s->mark_count;
    s->mark_count = kept;
    return any;
}

static bool screen_marked(const Screen *s, const Pane *pane, s32 *x, s32 *y)
{
    for (s32 i = 0; i < s->mark_count; i++)
    {
        if (s->marks[i].pane_gen == pane->gen)
        {
            *x = s->marks[i].x, *y = s->marks[i].y;
            return true;
        }
    }
    return false;
}

// the row the iterator is on, into at most w cells of line; how many there were
static s32 screen_read_row(Pane *pane, ScreenCell *line, s32 w, const GhosttyRenderStateColors *colors, f64 dim,
                           f64 contrast)
{
    s32 x = 0;
    while (x < w && ghostty_render_state_row_cells_next(pane->cells))
    {
        screen_read_cell(pane->cells, &line[x]);
        if (contrast > 1)
        {
            screen_contrast_cell(&line[x], colors, contrast);
        }
        if (dim > 0)
        {
            screen_dim_cell(&line[x], colors, dim);
        }
        x++;
    }
    return x;
}

// a wide character can't hang over the pane's edge
static void screen_cut_wide(ScreenCell *line, s32 w, const ScreenCell *blank)
{
    if (line[w - 1].width == 2)
    {
        u32 bg = line[w - 1].bg;
        line[w - 1] = *blank, line[w - 1].bg = bg;
    }
    if (line[0].width == 0)
    {
        line[0] = *blank;
    }
}

// a window smaller than its terminal: the cells viewport.c gives each of its rows
static void screen_draw_viewport(Screen *s, Pane *pane, s32 w, s32 h, const ScreenCell *blank,
                                 const GhosttyRenderStateColors *colors, f64 dim, f64 contrast)
{
    ArenaTemp scratch = scratch_begin(NULL);
    s32 columns = pane->view_columns, first, last;
    viewport_visible(pane, &first, &last);
    last++; // (a line's end can be on the terminal's next row)
    ScreenCell *cells = arena_push_array(scratch.arena, ScreenCell, (u64)(last - first + 1) * (u64)columns);
    for (s32 y = 0; y <= last && ghostty_render_state_row_iterator_next(pane->rows); y++)
    {
        ScreenCell *line = y >= first ? &cells[(y - first) * columns] : NULL;
        s32 x = 0;
        if (line && ghostty_render_state_row_get(pane->rows, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &pane->cells) ==
                        GHOSTTY_SUCCESS)
        {
            x = screen_read_row(pane, line, columns, colors, dim, contrast);
        }
        for (; line && x < columns; x++)
        {
            line[x] = *blank;
        }
    }
    for (s32 y = 0; y < h; y++)
    {
        ScreenCell *line = screen_at(s, pane->x, pane->y + y);
        s32 i = y + pane->rows_above, count = i < pane->view_row_count ? MIN(pane->view_rows[i].count, w) : 0;
        for (s32 x = 0; x < w; x++)
        {
            line[x] = x < count ? cells[pane->view_rows[i].start - first * columns + x] : *blank;
        }
        screen_cut_wide(line, w, blank);
    }
    scratch_end(scratch);
}

static bool screen_draw_pane(Screen *s, Pane *pane, bool full, f64 dim, f64 contrast)
{
    if (!pane->term || pane->w <= 0 || pane->h <= 0)
    {
        if (full)
        {
            screen_fill(s, pane->x, pane->y, pane->w, pane->h, COLOR_DEFAULT, COLOR_DEFAULT);
        }
        return full;
    }
    if (ghostty_render_state_update(pane->rs, pane->term) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    if ((dim > 0) != pane->dimmed)
    {
        full = true; // (focus came or went: every cell again)
    }
    pane->dimmed = dim > 0;
    GhosttyRenderStateColors colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    if ((dim > 0 || contrast > 1) &&
        ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_COLORS, &colors) != GHOSTTY_SUCCESS)
    {
        dim = 0, contrast = 1;
    }
    pane_images_update(pane);
    GhosttyRenderStateDirty dirty = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_DIRTY, &dirty);
    if (dirty == GHOSTTY_RENDER_STATE_DIRTY_FALSE && !full)
    {
        return false;
    }
    if (dirty == GHOSTTY_RENDER_STATE_DIRTY_FULL)
    {
        full = true;
    }
    u16 tcols = 0, trows = 0;
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_COLS, &tcols);
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_ROWS, &trows);
    // clip to the screen
    s32 w = MIN(pane->w, s->cols - pane->x), h = MIN(pane->h, s->rows - pane->y);
    if (w <= 0 || h <= 0 || pane->x < 0 || pane->y < 0)
    {
        ghostty_render_state_clean(pane->rs);
        return false;
    }
    // what's past the text: the pane's background, dimmed with the rest when it hasn't the focus
    ScreenCell blank = screen_blank_cell;
    if (dim > 0)
    {
        blank.bg = screen_fade(colors.background, screen_black, dim);
    }
    if (full)
    {
        screen_fill(s, pane->x, pane->y, w, h, COLOR_DEFAULT, blank.bg);
    }
    ghostty_render_state_get(pane->rs, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &pane->rows);
    if (pane->view_row_count)
    {
        screen_draw_viewport(s, pane, w, h, &blank, &colors, dim, contrast);
        ghostty_render_state_clean(pane->rs);
        return true;
    }
    u16 y = 0;
    s32 row = -1;
    for (;;)
    {
        if (full)
        {
            if (!ghostty_render_state_row_iterator_next(pane->rows))
            {
                break;
            }
            y = (u16)++row;
        }
        else if (!ghostty_render_state_row_iterator_next_dirty(pane->rows, &y))
        {
            break;
        }
        if (y >= h)
        {
            if (full)
            {
                break;
            }
            continue;
        }
        if (ghostty_render_state_row_get(pane->rows, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &pane->cells) !=
            GHOSTTY_SUCCESS)
        {
            continue;
        }
        ScreenCell *line = screen_at(s, pane->x, pane->y + y);
        for (s32 x = screen_read_row(pane, line, w, &colors, dim, contrast); x < w; x++)
        {
            line[x] = blank;
        }
        screen_cut_wide(line, w, &blank);
    }
    ghostty_render_state_clean(pane->rs);
    return true;
}

static void screen_fill(Screen *s, s32 x, s32 y, s32 w, s32 h, u32 fg, u32 bg)
{
    ScreenCell c = screen_blank_cell;
    c.fg = fg;
    c.bg = bg;
    for (s32 j = MAX(y, 0); j < MIN(y + h, s->rows); j++)
    {
        for (s32 i = MAX(x, 0); i < MIN(x + w, s->cols); i++)
        {
            *screen_at(s, i, j) = c;
        }
    }
}

static void screen_frame(Screen *s, s32 x, s32 y, s32 w, s32 h, u32 fg, u32 bg)
{
    s32 right = x + w - 1, bottom = y + h - 1;
    for (s32 i = x + 1; i < right; i++)
    {
        screen_put(s, i, y, "─", fg, bg);
        screen_put(s, i, bottom, "─", fg, bg);
    }
    for (s32 i = y + 1; i < bottom; i++)
    {
        screen_put(s, x, i, "│", fg, bg);
        screen_put(s, right, i, "│", fg, bg);
    }
    screen_put(s, x, y, "╭", fg, bg);
    screen_put(s, right, y, "╮", fg, bg);
    screen_put(s, x, bottom, "╰", fg, bg);
    screen_put(s, right, bottom, "╯", fg, bg);
}

// about to overwrite (x, y): a wide character it's half of goes, whole (half of one
// would leave the host and our record of it disagreeing)
static void screen_unwide(Screen *s, s32 x, s32 y)
{
    ScreenCell *c = screen_at(s, x, y);
    if (c->width == 0 && x > 0 && screen_at(s, x - 1, y)->width == 2)
    {
        ScreenCell *head = screen_at(s, x - 1, y);
        u32 bg = head->bg;
        *head = screen_blank_cell;
        head->bg = bg;
    }
    else if (c->width == 2 && x + 1 < s->cols && screen_at(s, x + 1, y)->width == 0)
    {
        ScreenCell *tail = screen_at(s, x + 1, y);
        u32 bg = tail->bg;
        *tail = screen_blank_cell;
        tail->bg = bg;
    }
}

static void screen_put(Screen *s, s32 x, s32 y, const char *glyph, u32 fg, u32 bg)
{
    screen_text(s, x, y, 1, glyph, fg, bg, 0);
}

// The columns the UTF-8 character at c takes (its utf8_len bytes, none of them NUL), by the table the terminal
// itself uses: 2 (wide: CJK, most emoji), 1, or 0 (a combining mark). A control is drawn as '?' (screen_text): 1.
static s32 screen_char_columns(const char *c)
{
    s32 length;
    return text_is_control(c) ? 1 : ghostty_unicode_codepoint_width((u32)utf8_decode((const u8 *)c, 4, &length));
}

// the columns text takes when screen_text draws it
static s32 screen_text_columns(const char *text)
{
    s32 columns = 0;
    for (const char *c = text; *c;)
    {
        s32 n = utf8_len((u8)*c);
        if ((s32)strnlen(c, (u64)n) < n)
        {
            break;
        }
        columns += screen_char_columns(c);
        c += n;
    }
    return columns;
}

// Text drawn at (x, y), at most max columns: the columns it took. A wide character takes two cells (the second of
// width 0, as the panes' are), or ends the text where only one is left; a combining mark joins the character before.
static s32 screen_text(Screen *s, s32 x, s32 y, s32 max, const char *text, u32 fg, u32 bg, u16 attrs)
{
    s32 used = 0;
    ScreenCell *last = NULL; // (the character a combining mark joins)
    for (const char *p = text; *p && used < max && x + used < s->cols;)
    {
        s32 n = utf8_len((u8)*p);
        if ((s32)strnlen(p, (u64)n) < n)
        {
            break;
        }
        s32 columns = screen_char_columns(p);
        if (columns == 2 && (used + 2 > max || x + used + 1 >= s->cols))
        {
            break;
        }
        bool on_screen = y >= 0 && y < s->rows && x + used >= 0;
        if (columns == 0)
        {
            if (on_screen && last && last->len + n <= (s32)sizeof last->text)
            {
                memcpy(last->text + last->len, p, (u64)n);
                last->len = (u8)(last->len + n);
            }
            p += n;
            continue;
        }
        last = NULL;
        if (on_screen)
        {
            screen_unwide(s, x + used, y);
            ScreenCell *c = screen_at(s, x + used, y);
            *c = screen_blank_cell;
            c->fg = fg;
            c->bg = bg;
            c->attrs = attrs;
            if (text_is_control(p))
            { // (drawn, not run by the host terminal)
                c->text[0] = '?';
                c->len = 1;
            }
            else
            {
                memcpy(c->text, p, (u64)n);
                c->len = (u8)n;
                last = c;
            }
            if (columns == 2)
            {
                c->width = 2;
                screen_unwide(s, x + used + 1, y);
                ScreenCell *tail = screen_at(s, x + used + 1, y);
                *tail = screen_blank_cell;
                tail->fg = fg;
                tail->bg = bg;
                tail->attrs = attrs;
                tail->width = 0;
                tail->len = 0;
            }
        }
        p += n;
        used += columns;
    }
    return used;
}

// ---------------------------------------------------------------------------

static void screen_sgr_color(Buffer *out, u32 c, s32 base)
{
    u32 v = c & 0xFFFFFF;
    if ((c >> 24) == 1)
    {
        if (base != 58 && v < 8)
        {
            buffer_printf(out, ";%u", (base == 38 ? 30 : 40) + v);
        }
        else if (base != 58 && v < 16)
        {
            buffer_printf(out, ";%u", (base == 38 ? 90 : 100) + v - 8);
        }
        else
        {
            buffer_printf(out, ";%d:5:%u", base, v);
        }
    }
    else if ((c >> 24) == 2)
    {
        buffer_printf(out, ";%d:2::%u:%u:%u", base, v >> 16, v >> 8 & 0xFF, v & 0xFF);
    }
}

static void screen_sgr(Buffer *out, const ScreenCell *c)
{
    buffer_append_text(out, "\x1b[0");
    u16 a = c->attrs;
    if (a & GHOSTTY_STYLE_FLAG_BOLD)
    {
        buffer_append_text(out, ";1");
    }
    if (a & GHOSTTY_STYLE_FLAG_FAINT)
    {
        buffer_append_text(out, ";2");
    }
    if (a & GHOSTTY_STYLE_FLAG_ITALIC)
    {
        buffer_append_text(out, ";3");
    }
    u32 ul = (a & GHOSTTY_STYLE_UNDERLINE_MASK) >> GHOSTTY_STYLE_UNDERLINE_SHIFT;
    if (ul == 1)
    {
        buffer_append_text(out, ";4");
    }
    else if (ul)
    {
        buffer_printf(out, ";4:%u", ul);
    }
    if (a & GHOSTTY_STYLE_FLAG_BLINK)
    {
        buffer_append_text(out, ";5");
    }
    if (!(a & GHOSTTY_STYLE_FLAG_INVERSE) != !(a & SCELL_SELECTED))
    {
        buffer_append_text(out, ";7"); // (selected: inverted)
    }
    if (a & GHOSTTY_STYLE_FLAG_INVISIBLE)
    {
        buffer_append_text(out, ";8");
    }
    if (a & GHOSTTY_STYLE_FLAG_STRIKETHROUGH)
    {
        buffer_append_text(out, ";9");
    }
    if (a & GHOSTTY_STYLE_FLAG_OVERLINE)
    {
        buffer_append_text(out, ";53");
    }
    screen_sgr_color(out, c->fg, 38);
    screen_sgr_color(out, c->bg, 48);
    screen_sgr_color(out, c->ul, 58);
    buffer_append_byte(out, 'm');
}

static bool screen_same_style(const ScreenCell *a, const ScreenCell *b)
{
    return a->fg == b->fg && a->bg == b->bg && a->ul == b->ul && a->attrs == b->attrs;
}

static bool screen_same(const ScreenCell *a, const ScreenCell *b)
{
    return screen_same_style(a, b) && a->width == b->width && a->len == b->len && !memcmp(a->text, b->text, a->len);
}

_Static_assert(sizeof(ScreenCell) % sizeof(u64) == 0, "screen_row_hash reads whole words");

// a row's cells as one number, to find rows that moved (a ScreenCell has no padding, and its unused text is zeroed)
static u64 screen_row_hash(const ScreenCell *row, s32 cols)
{
    // (FNV-1a taken a word at a time: a ScreenCell is a whole number of words)
    const u8 *b = (const u8 *)row;
    u64 h = 1469598103934665603ull, n = (u64)cols * sizeof *row / sizeof(u64);
    for (u64 i = 0; i < n; i++)
    {
        u64 word;
        memcpy(&word, b + i * sizeof word, sizeof word);
        h = (h ^ word) * 1099511628211ull;
    }
    return h;
}

// Output that scrolled: the host scrolls the rows it already shows, instead of being sent every row again (as tmux
// does). The band is the longest run of full-width rows that are the host's rows moved up; it scrolls inside a
// scroll region, and prev follows, so the diff below sends only the rows that came in.
static void screen_flush_scroll(Screen *s, Buffer *out)
{
    s32 rows = s->rows, cols = s->cols;
    if (rows < 4 || s->no_scroll)
    {
        return;
    }
    s32 changed = 0; // (a scroll changes a good part of the rows, typing one: comparing costs a tenth of hashing)
    for (s32 y = 0; y < rows; y++)
    {
        u64 first = (u64)y * (u64)cols;
        changed += memcmp(&s->cur[first], &s->prev[first], (u64)cols * sizeof *s->cur) != 0;
    }
    if (changed <= rows / 4)
    {
        return;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    u64 *now = arena_push_array(scratch.arena, u64, rows), *was = arena_push_array(scratch.arena, u64, rows);
    for (s32 y = 0; y < rows; y++)
    {
        now[y] = screen_row_hash(&s->cur[(u64)y * (u64)cols], cols);
        was[y] = screen_row_hash(&s->prev[(u64)y * (u64)cols], cols);
    }
    s32 best_len = 0, best_top = 0, best_k = 0;
    for (s32 k = 1; k < rows - 1; k++)
    {
        s32 run = 0;
        for (s32 y = 0; y + k < rows; y++)
        {
            run = now[y] == was[y + k] && now[y] != was[y] ? run + 1 : 0;
            if (run > best_len)
            {
                best_len = run, best_top = y - run + 1, best_k = k;
            }
        }
    }
    // (rows already in place don't count: blank rows that stay blank aren't a scroll; and it's worth it when it
    // saves a good part of the screen)
    if (best_len >= 3 && best_len > rows / 4)
    {
        s32 top = best_top, k = best_k, bottom = best_top + best_len - 1 + k; // the region, in the host's rows
        bool moved = true;
        for (s32 y = top; y < top + best_len && moved; y++) // (the hashes matched: make sure)
        {
            moved =
                !memcmp(&s->cur[(u64)y * (u64)cols], &s->prev[(u64)(y + k) * (u64)cols], (u64)cols * sizeof *s->cur);
        }
        if (moved)
        {
            // (default colors first: the rows scrolled in are cleared with the current background)
            buffer_printf(out, "\x1b[0m\x1b[%d;%dr\x1b[%dS\x1b[r", top + 1, bottom + 1, k);
            memmove(&s->prev[(u64)top * (u64)cols], &s->prev[(u64)(top + k) * (u64)cols],
                    (u64)(bottom - top + 1 - k) * (u64)cols * sizeof *s->prev);
            for (u64 i = (u64)(bottom - k + 1) * (u64)cols; i < (u64)(bottom + 1) * (u64)cols; i++)
            {
                s->prev[i] = screen_blank_cell;
            }
        }
    }
    scratch_end(scratch);
}

static inline void screen_flush(Screen *s, Buffer *out, Pane *cursor_pane)
{
    u64 start = out->len;
    buffer_append_text(out, "\x1b[?2026h");
    u64 body = out->len;
    if (s->repaint)
    {
        buffer_append_text(out, "\x1b[0m\x1b[H\x1b[2J");
    }
    else
    {
        screen_flush_scroll(s, out); // (moves the host's cursor and resets its style: both unknown below)
    }
    s32 cx = -1, cy = -1;                 // where the host cursor is (unknown)
    ScreenCell style = screen_blank_cell; // the host's current style
    bool style_known = s->repaint;        // (just reset)
    for (s32 y = 0; y < s->rows; y++)
    {
        ScreenCell *cur = &s->cur[(u64)y * (u64)s->cols], *prev = &s->prev[(u64)y * (u64)s->cols];
        for (s32 x = 0; x < s->cols; x++)
        {
            if (!s->repaint && screen_same(&cur[x], &prev[x]))
            {
                continue;
            }
            // the tail of a wide character: draw its head
            if (cur[x].width == 0)
            {
                if (x == 0 || cur[x - 1].width != 2)
                {
                    cur[x] = screen_blank_cell; // (an orphan: draw a blank)
                }
                else if (cx == x)
                { // (head just drawn: it covered this)
                    prev[x] = cur[x];
                    continue;
                }
                else
                {
                    x--;
                }
            }
            ScreenCell *c = &cur[x];
            if (s->repaint && c->len == 0 && screen_same_style(c, &screen_blank_cell) && c->width == 1)
            {
                prev[x] = *c; // (cleared already)
                continue;
            }
            if (cx != x || cy != y)
            {
                if (cy == y && x > cx && x - cx <= 4 && cx >= 0)
                {
                    buffer_printf(out, "\x1b[%dC", x - cx);
                }
                else
                {
                    buffer_printf(out, "\x1b[%d;%dH", y + 1, x + 1);
                }
            }
            if (!style_known || !screen_same_style(c, &style))
            {
                screen_sgr(out, c);
                style = *c;
                style_known = true;
            }
            bool joined = c->len > utf8_len((u8)c->text[0]); // (hosts differ in how wide they draw it)
            if (joined && c->width == 2)
            { // (one that draws it narrower leaves the second cell as it was)
                buffer_printf(out, "  \x1b[%d;%dH", y + 1, x + 1);
            }
            for (s32 i = x + c->width; joined && i < MIN(x + 6, s->cols); i++)
            { // (and one that draws it wider writes over the next ones: drawn again)
                prev[i].len = 0, prev[i].width = 3;
            }
            if (c->len)
            {
                buffer_append(out, c->text, c->len);
            }
            else
            {
                buffer_append_byte(out, ' ');
            }
            prev[x] = *c;
            s32 adv = c->width == 2 ? 2 : 1;
            if (c->width == 2 && x + 1 < s->cols)
            {
                prev[x + 1] = cur[x + 1];
            }
            cx = joined ? -1 : x + adv; // (the next one says its place)
            cy = y;
            if (c->width == 2)
            {
                x++;
            }
        }
    }
    s->repaint = false;
    if (style_known && !screen_same_style(&style, &screen_blank_cell))
    {
        buffer_append_text(out, "\x1b[0m");
    }

    // the cursor: the focused pane's
    bool on = false;
    s32 x = 0, y = 0, shape = 0;
    if (cursor_pane && cursor_pane->term && cursor_pane->rs)
    {
        GhosttyRenderStateCursor cur = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
        if (ghostty_render_state_get(cursor_pane->rs, GHOSTTY_RENDER_STATE_DATA_CURSOR, &cur) == GHOSTTY_SUCCESS &&
            cur.visible && cur.viewport_has_value)
        {
            x = cur.viewport_x - (cur.wide_tail ? 1 : 0), y = cur.viewport_y;
            on = viewport_to_window(cursor_pane, &x, &y);
            x += cursor_pane->x, y += cursor_pane->y;
            switch (cur.visual_style)
            {
                case GHOSTTY_CURSOR_STYLE_BAR:
                    shape = cur.blinking ? 5 : 6;
                    break;
                case GHOSTTY_CURSOR_STYLE_UNDERLINE:
                    shape = cur.blinking ? 3 : 4;
                    break;
                case GHOSTTY_CURSOR_STYLE_BLOCK:
                case GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW: // (the host has no hollow block: a block)
                case GHOSTTY_CURSOR_STYLE_MAX_VALUE:
                    shape = cur.blinking ? 1 : 2;
                    break;
            }
        }
    }
    on = on && !screen_covers(s, x, y);
    bool moved = cx != -1; // (drawing moved the host cursor)
    if (on)
    {
        if (moved || !s->cursor_on || x != s->cursor_x || y != s->cursor_y)
        {
            buffer_printf(out, "\x1b[%d;%dH", y + 1, x + 1);
        }
        if (shape != s->cursor_shape)
        {
            buffer_printf(out, "\x1b[%d q", shape);
        }
        if (!s->cursor_on)
        {
            buffer_append_text(out, "\x1b[?25h");
        }
    }
    else if (s->cursor_on)
    {
        buffer_append_text(out, "\x1b[?25l");
    }
    s->cursor_on = on;
    s->cursor_x = x;
    s->cursor_y = y;
    s->cursor_shape = on ? shape : s->cursor_shape;
    if (out->len == body)
    {
        out->len = start; // nothing changed: write nothing
        if (out->p)
        {
            out->p[start] = 0;
        }
        return;
    }
    buffer_append_text(out, "\x1b[?2026l");
}
