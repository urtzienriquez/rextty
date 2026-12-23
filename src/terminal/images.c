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
