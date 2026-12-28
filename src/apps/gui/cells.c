// The screen's cells -> glyphs: shaping each row with HarfBuzz, kept until the row changes.

static u32 gui_cells_pack(GhosttyColorRgb c, u8 a)
{
    return (u32)c.r | (u32)c.g << 8 | (u32)c.b << 16 | (u32)a << 24;
}

static GhosttyColorRgb gui_cells_rgb(u32 c, GhosttyColorRgb def)
{
    if ((c >> 24) == 1)
    {
        return app.theme.palette[c & 0xFF];
    }
    if ((c >> 24) == 2)
    {
        return (GhosttyColorRgb){(u8)(c >> 16), (u8)(c >> 8), (u8)c};
    }
    return def;
}

static void gui_cells_put_glyph(Row *r, Glyph g, s32 x, s32 y, s32 x_off, GhosttyColorRgb fg, u8 alpha, u8 flags)
{
    if (!g.w)
    {
        return;
    }
    // (emptied each build: grows only once)
    *arena_array_push(gui.grid_arena, r->text, r->n, r->cap) = (CellText){
        .glyph_x = g.x,
        .glyph_y = g.y,
        .glyph_w = g.w,
        .glyph_h = g.h,
        .left = (s16)(g.left + x_off),
        .top = g.top,
        .col = (u16)x,
        .row = (u16)y,
        .color = {fg.r, fg.g, fg.b, alpha},
        .atlas = g.atlas,
        .flags = flags,
    };
}

#define MAX_CPS 8
typedef struct
{
    u32 cp[MAX_CPS];
    s32 ncp, face, style, cells;
    GhosttyColorRgb fg;
    u8 alpha;
    bool space; // a space: no glyph of its own, but it doesn't end a run
} CellInfo;

static s32 gui_cells_decode_utf8(const char *s, s32 len, u32 *out, s32 max)
{
    s32 n = 0;
    for (s32 i = 0; i < len && n < max;)
    {
        s32 length;
        s32 cp = utf8_decode((const u8 *)s + i, (u64)(len - i), &length);
        if (cp < 0)
        {
            break; // (cut off)
        }
        out[n++] = (u32)cp;
        i += length;
    }
    return n;
}

// one row of the screen: its backgrounds into gui.bg, its glyphs into r
static void gui_cells_build_row(s32 y, s32 cursor_x, Row *r)
{
    s32 cols = app.scr.cols;
    r->n = 0;
    ArenaTemp scratch = scratch_begin(NULL);
    CellInfo *info = arena_push_array(scratch.arena, CellInfo, cols);
    const ScreenCell *line = &app.scr.cur[(u64)y * (u64)cols];
    const Theme *th = &app.theme;
    for (s32 x = 0; x < cols; x++)
    {
        const ScreenCell *sc = &line[x];
        CellInfo *c = &info[x];
        c->ncp = 0;
        c->space = false;
        c->cells = sc->width == 2 ? 2 : 1;
        GhosttyColorRgb fg = gui_cells_rgb(sc->fg, th->foreground), bg = gui_cells_rgb(sc->bg, th->background);
        u16 a = sc->attrs;
        if (a & GHOSTTY_STYLE_FLAG_INVERSE)
        {
            GhosttyColorRgb t = fg;
            fg = bg, bg = t;
        }
        if (a & SCELL_SELECTED)
        {
            bg = th->selection_background, fg = th->has_selection_foreground ? th->selection_foreground : fg;
        }
        gui.bg[(u64)y * (u64)cols + (u64)x] = gui_cells_pack(bg, 255);
        c->fg = fg;
        c->alpha = (a & GHOSTTY_STYLE_FLAG_FAINT) ? 128 : 255;
        c->style =
            ((a & GHOSTTY_STYLE_FLAG_BOLD) ? STYLE_BOLD : 0) | ((a & GHOSTTY_STYLE_FLAG_ITALIC) ? STYLE_ITALIC : 0);
        if (sc->width == 0)
        {
            continue; // (the second half of a wide character)
        }
        s32 ul = (s32)((a & GHOSTTY_STYLE_UNDERLINE_MASK) >> GHOSTTY_STYLE_UNDERLINE_SHIFT);
        if (ul)
        {
            static const s32 kinds[] = {0,
                                        DECO_UNDERLINE,
                                        DECO_UNDERLINE_DOUBLE,
                                        DECO_UNDERLINE_CURLY,
                                        DECO_UNDERLINE_DOTTED,
                                        DECO_UNDERLINE_DASHED};
            if (ul < (s32)array_count(kinds))
            {
                gui_cells_put_glyph(r, font_deco(kinds[ul], c->cells), x, y, 0, gui_cells_rgb(sc->ul, fg), c->alpha, 0);
            }
        }
        if (a & GHOSTTY_STYLE_FLAG_STRIKETHROUGH)
        {
            gui_cells_put_glyph(r, font_deco(DECO_STRIKETHROUGH, c->cells), x, y, 0, fg, c->alpha, 0);
        }
        if (a & GHOSTTY_STYLE_FLAG_OVERLINE)
        {
            gui_cells_put_glyph(r, font_deco(DECO_OVERLINE, c->cells), x, y, 0, fg, c->alpha, 0);
        }
        if (a & SCELL_CURSOR)
        { // (where the cursor will be in a pane without the focus, as Ghostty's splits)
            gui_cells_put_glyph(r, font_deco(DECO_CURSOR_HOLLOW, c->cells), x, y, 0, th->cursor, 255, 0);
        }
        if ((a & GHOSTTY_STYLE_FLAG_INVISIBLE) || !sc->len)
        {
            continue;
        }
        c->ncp = gui_cells_decode_utf8(sc->text, sc->len, c->cp, MAX_CPS);
        if (c->ncp && c->cp[0] == 0x10EEEE)
        { // (the place of a part of an image: the image is drawn there)
            c->ncp = 0;
        }
        if (c->ncp == 1 && c->cp[0] == ' ')
        {
            c->ncp = 0;
            c->space = true;
        }
        if (c->ncp)
        {
            c->face = font_face_for(c->cp[0], c->style, font_presentation_is_emoji(c->cp, c->ncp));
        }
    }
    // runs of text in one face and style, shaped together (ligatures). Spaces stay in a run of the face that has
    // them, as in Ghostty: a row of words is a few calls to HarfBuzz, not one a word (each call costs more than
    // the letters it shapes).
    s32 space_face[4] = {-1, -1, -1, -1}; // by style, asked once
    static u32 rcp[1024], rcl[1024];
    static ShapedGlyph sg[1024];
    for (s32 x = 0; x < cols;)
    {
        CellInfo *c = &info[x];
        if (!c->ncp)
        {
            x++;
            continue;
        }
        if (c->face == FACE_SPRITE)
        {
            gui_cells_put_glyph(r, font_sprite(c->cp[0], c->cells), x, y, 0, c->fg, c->alpha, 0);
            x += c->cells;
            continue;
        }
        if (space_face[c->style] < 0)
        {
            space_face[c->style] = font_face_for(' ', c->style, false);
        }
        bool takes_spaces = space_face[c->style] == c->face;
        s32 start = x, n = 0, text_n = 0,
            text_end = x; // (up to the last cell with text: trailing spaces aren't shaped)
        while (x < cols && n + MAX_CPS <= (s32)array_count(rcp) && info[x].style == c->style &&
               ((info[x].ncp && info[x].face == c->face) || (info[x].space && takes_spaces)))
        {
            if (x != start && (x == cursor_x || x - 1 == cursor_x))
            {
                break; // (the cursor's cell stands alone)
            }
            bool space = info[x].space;
            if (space)
            {
                rcp[n] = ' ', rcl[n++] = (u32)(x - start);
            }
            for (s32 i = 0; i < info[x].ncp; i++)
            {
                rcp[n] = info[x].cp[i], rcl[n++] = (u32)(x - start);
            }
            x += info[x].cells;
            if (!space)
            {
                text_n = n, text_end = x;
            }
        }
        n = text_n, x = text_end;
        s32 ng = font_shape(c->face, rcp, rcl, n, sg, (s32)array_count(sg));
        for (s32 i = 0; i < ng; i++)
        {
            s32 cx = start + sg[i].cell;
            gui_cells_put_glyph(r, sg[i].g, cx, y, sg[i].x_off, info[cx].fg, info[cx].alpha, 0);
        }
    }
    scratch_end(scratch);
}

// Output that scrolled: a row that changed into what another changed row was built from takes that row's glyphs and
// backgrounds, with its row number changed, instead of being shaped again (the GUI's side of screen_flush_scroll).
// Only changed rows are looked at, so a frame without changes does no more work.
static void gui_cells_reuse_moved(s32 cursor_y)
{
    s32 cols = gui.cols, rows = gui.rows;
    u64 row_bytes = (u64)cols * sizeof(ScreenCell);
    ArenaTemp scratch = scratch_begin(NULL);
    s32 *dirty = arena_push_array(scratch.arena, s32, rows);
    s32 dirty_count = 0;
    for (s32 y = 0; y < rows; y++)
    {
        if (!gui.row_ok[y] || memcmp(&app.scr.cur[(u64)y * (u64)cols], &gui.built[(u64)y * (u64)cols], row_bytes))
        {
            dirty[dirty_count++] = y;
        }
    }
    if (dirty_count < 2)
    {
        scratch_end(scratch);
        return;
    }
    u64 *now_hash = arena_push_array(scratch.arena, u64, dirty_count);
    u64 *was_hash = arena_push_array(scratch.arena, u64, dirty_count);
    s32 *source = arena_push_array(scratch.arena, s32, dirty_count); // the dirty index a row takes, or -1
    bool *taken = arena_push_array(scratch.arena, bool, dirty_count);
    for (s32 i = 0; i < dirty_count; i++)
    {
        now_hash[i] = screen_row_hash(&app.scr.cur[(u64)dirty[i] * (u64)cols], cols);
        was_hash[i] = screen_row_hash(&gui.built[(u64)dirty[i] * (u64)cols], cols);
        source[i] = -1;
    }
    s32 moved_count = 0;
    for (s32 i = 0; i < dirty_count; i++)
    {
        if (dirty[i] == cursor_y)
        {
            continue; // (the cursor's cell is shaped apart)
        }
        for (s32 j = 0; j < dirty_count; j++)
        {
            if (j != i && !taken[j] && gui.row_ok[dirty[j]] && was_hash[j] == now_hash[i] &&
                !memcmp(&app.scr.cur[(u64)dirty[i] * (u64)cols], &gui.built[(u64)dirty[j] * (u64)cols], row_bytes))
            {
                source[i] = j, taken[j] = true, moved_count++;
                break;
            }
        }
    }
    if (moved_count == 0)
    {
        scratch_end(scratch);
        return;
    }
    // (what the sources hold is copied first: a row can take another's place and give its own away)
    Row *old_rows = arena_push_array(scratch.arena, Row, dirty_count);
    u32 *old_bg = arena_push_array(scratch.arena, u32, (u64)dirty_count * (u64)cols);
    for (s32 i = 0; i < dirty_count; i++)
    {
        old_rows[i] = gui.row_cache[dirty[i]];
        memcpy(&old_bg[(u64)i * (u64)cols], &gui.bg[(u64)dirty[i] * (u64)cols], (u64)cols * sizeof(u32));
    }
    s32 next_free = 0; // the rows nobody took give their room to the rows built again
    for (s32 i = 0; i < dirty_count; i++)
    {
        s32 y = dirty[i];
        if (source[i] < 0)
        {
            while (taken[next_free])
            {
                next_free++;
            }
            gui.row_cache[y] = old_rows[next_free++];
            gui.row_ok[y] = false;
            continue;
        }
        Row *r = &gui.row_cache[y];
        *r = old_rows[source[i]];
        for (s32 t = 0; t < r->n; t++)
        {
            r->text[t].row = (u16)y;
        }
        memcpy(&gui.bg[(u64)y * (u64)cols], &old_bg[(u64)source[i] * (u64)cols], (u64)cols * sizeof(u32));
        memcpy(&gui.built[(u64)y * (u64)cols], &app.scr.cur[(u64)y * (u64)cols], row_bytes);
        gui.row_ok[y] = true;
    }
    scratch_end(scratch);
}
