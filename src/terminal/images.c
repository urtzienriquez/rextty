// Images: the PNG decoder libghostty-vt needs, and each pane's list of images
// to draw, read from its render state when it changes.

static u64 images_serial;

// libghostty-vt has no PNG decoder of its own: without one it rejects PNGs
static bool images_decode_png(void *context, const GhosttyAllocator *alloc, const u8 *data, u64 len,
                              GhosttySysImage *out)
{
    (void)context;
    png_image img;
    memset(&img, 0, sizeof img);
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&img, data, len))
    {
        return false;
    }
    img.format = PNG_FORMAT_RGBA;
    // (one the terminal wouldn't keep isn't decoded: a few KB of PNG can be a gigabyte of pixels)
    if (img.width == 0 || img.height == 0 || (u64)img.width * img.height * 4 > PANE_IMAGE_BYTES)
    {
        png_image_free(&img);
        return false;
    }
    u64 n = (u64)img.width * img.height * 4;
    u8 *px = ghostty_alloc(alloc, n);
    if (!px)
    {
        png_image_free(&img);
        return false;
    }
    if (!png_image_finish_read(&img, NULL, px, 0, NULL))
    {
        ghostty_free(alloc, px, n);
        png_image_free(&img);
        return false;
    }
    out->width = img.width;
    out->height = img.height;
    out->data = px;
    out->data_len = n;
    return true;
}

// Images are decoded and put together as output is read, and a few bytes can ask for much (a small PNG or zlib stream
// for hundreds of MB, an animation's command of 20 bytes for all of an image's pixels again): the programs of all panes
// get this much of a second together, and the rest of their image commands is left out (one, however long it takes, is
// always done).
#define IMAGE_BUDGET_MS 250.0
#define IMAGE_BYTES_A_MS 1024  // (more for what it sends: pictures are large, and take some 20 ms a MB)
#define IMAGE_COMMANDS_MAX 100 // (in a row before the images are counted: pane_images_limit)

static struct
{
    f64 second_at, spent_ms;
} image_budget;

// Output to a terminal, its image commands within the budget.
static void images_vt_write(Pane *pane, const u8 *data, u64 size)
{
    s32 command_count = 0;
    f64 began = time_now_ms();
    for (u64 at = 0; at < size;)
    { // (the library's own parser says where a command starts and ends: there are more spellings than ESC _ G)
        GhosttyTerminalWriteStop stop = GHOSTTY_INIT_SIZED(GhosttyTerminalWriteStop);
        if (ghostty_terminal_vt_write_until(pane->term, data + at, size - at,
                                            GHOSTTY_TERMINAL_BOUNDARY_APC_START | GHOSTTY_TERMINAL_BOUNDARY_APC_END,
                                            &stop) != GHOSTTY_SUCCESS)
        {
            break;
        }
        at += stop.consumed;
        image_budget.spent_ms = MAX(image_budget.spent_ms - (f64)stop.consumed / IMAGE_BYTES_A_MS, -IMAGE_BUDGET_MS);
        if (!stop.reached)
        {
            continue;
        }
        f64 now = time_now_ms();
        if (stop.reached & GHOSTTY_TERMINAL_BOUNDARY_APC_END)
        {
            image_budget.spent_ms += now - began;
            if (++command_count % IMAGE_COMMANDS_MAX == 0)
            {
                pane_images_limit(pane);
            }
        }
        if (now - image_budget.second_at >= 1000)
        {
            image_budget.second_at = now, image_budget.spent_ms = MIN(image_budget.spent_ms, 0);
        }
        if (stop.reached & GHOSTTY_TERMINAL_BOUNDARY_APC_START && image_budget.spent_ms > IMAGE_BUDGET_MS)
        {
            ghostty_terminal_vt_write(pane->term, (const u8 *)"?", 1); // (a command that means nothing)
        }
        began = now;
    }
    if (command_count)
    {
        pane_images_limit(pane);
    }
}

static void images_init(void)
{
    ghostty_sys_set(GHOSTTY_SYS_OPT_DECODE_PNG, (const void *)images_decode_png);
}

static s32 images_by_order(const void *a, const void *b)
{ // layer, then z
    const PaneImage *x = a, *y = b;
    if (x->layer != y->layer)
    {
        return x->layer < y->layer ? -1 : 1;
    }
    return (x->z > y->z) - (x->z < y->z);
}

static void pane_images_update(Pane *p)
{
    if (!p->rs)
    {
        return;
    }
    u64 gen = 0;
    ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_IMAGE_PLACEMENTS_GENERATION, &gen);
    if (p->imgs_read && gen == p->imgs_gen)
    {
        return;
    }
    p->imgs_read = true;
    p->imgs_gen = gen;
    if (!p->img_it && ghostty_render_state_image_iterator_new(NULL, &p->img_it) != GHOSTTY_SUCCESS)
    {
        return;
    }
    s32 was = p->image_count;
    p->image_count = 0;
    if (ghostty_render_state_get(p->rs, GHOSTTY_RENDER_STATE_DATA_IMAGE_ITERATOR, &p->img_it) == GHOSTTY_SUCCESS)
    {
        while (ghostty_render_state_image_iterator_next(p->img_it))
        {
            GhosttyImageProtocol proto = GHOSTTY_IMAGE_PROTOCOL_KITTY;
            GhosttyImageLayer layer = GHOSTTY_IMAGE_LAYER_ABOVE_TEXT;
            PaneImage m = {0};
            s32 col = 0, row = 0, z = 0;
            GhosttyRenderStateImageData keys[] = {
                GHOSTTY_RENDER_STATE_IMAGE_DATA_PROTOCOL,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_ID,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_IMAGE_GENERATION,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_LAYER,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_Z,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_COL,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_VIEWPORT_ROW,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_X,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_CELL_OFFSET_Y,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_WIDTH,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_PIXEL_HEIGHT,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_X,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_Y,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_WIDTH,
                GHOSTTY_RENDER_STATE_IMAGE_DATA_SOURCE_HEIGHT,
            };
            void *values[] = {&proto, &m.id, &m.gen, &layer, &z,    &col,  &row, &m.ox,
                              &m.oy,  &m.w,  &m.h,   &m.sx,  &m.sy, &m.sw, &m.sh};
            if (ghostty_render_state_image_get_multi(p->img_it, 15, keys, values, NULL) != GHOSTTY_SUCCESS)
            {
                continue;
            }
            if (proto != GHOSTTY_IMAGE_PROTOCOL_KITTY || !m.w || !m.h || !m.sw || !m.sh)
            {
                continue;
            }
            m.layer = (s32)layer, m.z = z, m.col = col, m.row = row;
            viewport_place(p, &m.col, &m.row);
            *arena_array_push(p->arena, p->imgs, p->image_count, p->image_capacity) = m;
        }
    }
    if (p->image_count > 1)
    {
        qsort(p->imgs, (u64)p->image_count, sizeof *p->imgs, images_by_order);
    }
    if (p->image_count || was)
    {
        images_serial++;
    }
}

static void pane_images_free(Pane *pane)
{
    ghostty_render_state_image_iterator_free(pane->img_it);
    if (pane->image_count)
    {
        images_serial++;
    }
    pane->img_it = NULL;
    pane->image_count = 0; // (the room stays for the next list)
    pane->imgs_read = false;
}

static GhosttyKittyGraphicsImage images_find(Pane *pane, u32 id)
{
    GhosttyKittyGraphics g = NULL;
    if (!pane->term || ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &g) != GHOSTTY_SUCCESS ||
        !g)
    {
        return NULL;
    }
    return ghostty_kitty_graphics_image(g, id);
}

static inline bool pane_image_exists(Pane *pane, u32 id)
{
    return images_find(pane, id) != NULL;
}

static u64 pane_image_gen(Pane *pane, u32 id)
{
    GhosttyKittyGraphicsImage img = images_find(pane, id);
    u64 gen = 0;
    if (img)
    {
        ghostty_kitty_graphics_image_get(img, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_GENERATION, &gen);
    }
    return gen;
}

static bool pane_image_pixels(Pane *pane, u32 id, ImagePixels *out)
{
    GhosttyKittyGraphicsImage img = images_find(pane, id);
    if (!img)
    {
        return false;
    }
    GhosttyString px = {0};
    GhosttyKittyImageFormat fmt = GHOSTTY_KITTY_IMAGE_FORMAT_RGBA;
    if (ghostty_kitty_graphics_image_get(img, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_WIDTH, &out->w) != GHOSTTY_SUCCESS ||
        ghostty_kitty_graphics_image_get(img, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_HEIGHT, &out->h) != GHOSTTY_SUCCESS ||
        ghostty_kitty_graphics_image_get(img, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_FORMAT, &fmt) != GHOSTTY_SUCCESS ||
        ghostty_kitty_graphics_image_get(img, GHOSTTY_KITTY_GRAPHICS_IMAGE_DATA_PIXELS, &px) != GHOSTTY_SUCCESS)
    {
        return false;
    }
    s32 bpp = fmt == GHOSTTY_KITTY_IMAGE_FORMAT_RGB          ? 3
              : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_RGBA       ? 4
              : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY_ALPHA ? 2
              : fmt == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY       ? 1
                                                             : 0;
    if (!bpp || !px.ptr || px.len < (u64)out->w * out->h * (u64)bpp)
    {
        return false;
    }
    out->px = px.ptr;
    out->len = px.len;
    out->format = (s32)fmt;
    return true;
}

// libghostty limits the bytes of a terminal's images, not how many there are, and each one placed makes the next
// slower to place (30,000 of one pixel, 1 MB of output, took 9 s). More than a program that shows images has.
#define IMAGES_PLACED_MAX 2000

static void pane_images_limit(Pane *pane)
{
    GhosttyKittyGraphics graphics = NULL;
    u64 stored = 0;
    if (ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS, &graphics) != GHOSTTY_SUCCESS ||
        !graphics ||
        ghostty_kitty_graphics_get(graphics, GHOSTTY_KITTY_GRAPHICS_DATA_GENERATION, &stored) != GHOSTTY_SUCCESS ||
        stored == pane->images_stored)
    {
        return;
    }
    pane->images_stored = stored;
    GhosttyKittyGraphicsPlacementIterator placement = NULL;
    if (ghostty_kitty_graphics_placement_iterator_new(NULL, &placement) != GHOSTTY_SUCCESS)
    {
        return;
    }
    s32 count = 0;
    if (ghostty_kitty_graphics_get(graphics, GHOSTTY_KITTY_GRAPHICS_DATA_PLACEMENT_ITERATOR, &placement) ==
        GHOSTTY_SUCCESS)
    {
        while (count <= IMAGES_PLACED_MAX && ghostty_kitty_graphics_placement_next(placement))
        {
            count++;
        }
    }
    ghostty_kitty_graphics_placement_iterator_free(placement);
    if (count > IMAGES_PLACED_MAX)
    {
        LOG("pane %s: more than %d images placed: all of them go", pane->block_id, IMAGES_PLACED_MAX);
        u64 none = 0, bytes = PANE_IMAGE_BYTES;
        ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &none);
        ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &bytes);
    }
}

// the pieces of rectangles less what `cover` covers: how many there are now
static s32 image_rects_subtract(ImageRect *rects, s32 count, ImageRect cover)
{
    ImageRect left[IMAGE_PIECES_MAX];
    s32 left_count = 0;
    for (s32 i = 0; i < count; i++)
    {
        ImageRect a = rects[i];
        s64 top = MIN(MAX(a.y0, cover.y0), a.y1), bottom = MAX(MIN(a.y1, cover.y1), top);
        ImageRect parts[4] = {{a.x0, a.y0, a.x1, top},
                              {a.x0, bottom, a.x1, a.y1},
                              {a.x0, top, MIN(a.x1, cover.x0), bottom},
                              {MAX(a.x0, cover.x1), top, a.x1, bottom}};
        for (s32 j = 0; j < 4; j++)
        {
            if (parts[j].x0 < parts[j].x1 && parts[j].y0 < parts[j].y1 && left_count < IMAGE_PIECES_MAX)
            {
                left[left_count++] = parts[j];
            }
        }
    }
    memcpy(rects, left, sizeof *left * (u64)left_count);
    return left_count;
}

static s32 pane_image_pieces(const Pane *pane, const PaneImage *image, s32 bottom, s32 cell_w, s32 cell_h,
                             ImageRect *pieces)
{
    s64 x = (s64)image->col * cell_w + image->ox, y = (s64)image->row * cell_h + image->oy;
    s32 columns = MIN(pane->w, app.scr.cols - pane->x), rows = MIN(pane->h, bottom - pane->y);
    pieces[0] = (ImageRect){MAX(x, 0), MAX(y, 0), MIN(x + image->w, (s64)columns * cell_w),
                            MIN(y + image->h, (s64)rows * cell_h)};
    s32 count = pieces[0].x0 < pieces[0].x1 && pieces[0].y0 < pieces[0].y1;
    for (s32 i = pane->z; i < app.float_count && count; i++)
    { // (the floats over it: float i is at z i + 1)
        const FloatLayer *f = &app.floats[i];
        count = image_rects_subtract(pieces, count,
                                     (ImageRect){(s64)(f->x - pane->x) * cell_w, (s64)(f->y - pane->y) * cell_h,
                                                 (s64)(f->x + f->w - pane->x) * cell_w,
                                                 (s64)(f->y + f->h - pane->y) * cell_h});
    }
    for (s32 i = 0; i < app.overlay_count && count; i++)
    {
        const OverlayBox *b = &app.overlays[i];
        count = image_rects_subtract(pieces, count,
                                     (ImageRect){(s64)(b->x - pane->x) * cell_w, (s64)(b->y - pane->y) * cell_h,
                                                 (s64)(b->x + b->w - pane->x) * cell_w,
                                                 (s64)(b->y + b->h - pane->y) * cell_h});
    }
    return count;
}
