// Images: a texture per pane image (and pixel generation), drawn cut to its pane.

typedef struct
{
    u64 pane, gen;
    u32 id, tex;
    s32 w, h;
    bool used;
} ImageTex;

// (in the window's arena)
static ImageTex *gui_image_textures;
static s32 image_texture_count, image_texture_capacity;
static GlImage *gui_frame_images;
static s32 frame_image_count, frame_image_capacity;

static const ImageTex *gui_image_texture(Pane *p, const PaneImage *m)
{
    for (s32 i = 0; i < image_texture_count; i++)
    {
        if (gui_image_textures[i].pane == p->gen && gui_image_textures[i].id == m->id &&
            gui_image_textures[i].gen == m->gen)
        {
            gui_image_textures[i].used = true;
            return &gui_image_textures[i];
        }
    }
    ImagePixels px;
    if (!pane_image_pixels(p, m->id, &px))
    {
        return NULL;
    }
    u64 n = (u64)px.w * px.h;
    const u8 *rgba = px.px;
    ArenaTemp scratch = scratch_begin(NULL);
    if (px.format != GHOSTTY_KITTY_IMAGE_FORMAT_RGBA)
    { // (the texture wants RGBA)
        u8 *conv = arena_push(scratch.arena, n * 4);
        for (u64 i = 0; i < n; i++)
        {
            u8 *o = conv + i * 4;
            switch (px.format)
            {
                case GHOSTTY_KITTY_IMAGE_FORMAT_RGB:
                    memcpy(o, px.px + i * 3, 3), o[3] = 255;
                    break;
                case GHOSTTY_KITTY_IMAGE_FORMAT_GRAY_ALPHA:
                    o[0] = o[1] = o[2] = px.px[i * 2], o[3] = px.px[i * 2 + 1];
                    break;
                case GHOSTTY_KITTY_IMAGE_FORMAT_GRAY:
                    o[0] = o[1] = o[2] = px.px[i], o[3] = 255;
                    break;
                case GHOSTTY_KITTY_IMAGE_FORMAT_RGBA: // (not converted: see above)
                case GHOSTTY_KITTY_IMAGE_FORMAT_PNG:  // (decoded to RGBA by libghostty)
                case GHOSTTY_KITTY_IMAGE_FORMAT_MAX_VALUE:
                    memset(o, 0, 4);
                    break;
            }
        }
        rgba = conv;
    }
    u32 tex = gl_image_texture(rgba, (s32)px.w, (s32)px.h);
    scratch_end(scratch);
    if (!tex)
    {
        return NULL;
    }
    ImageTex *t = arena_array_push(gui.arena, gui_image_textures, image_texture_count, image_texture_capacity);
    *t = (ImageTex){p->gen, m->gen, m->id, tex, (s32)px.w, (s32)px.h, true};
    return t;
}

// every pane's images for this frame, and the textures nothing can show again freed
static void gui_images_build(s32 cw, s32 ch)
{
    frame_image_count = 0;
    for (s32 i = 0; i < image_texture_count; i++)
    {
        gui_image_textures[i].used = false;
    }
    s32 bottom = app.pick.on ? picker_top() : app.scr.rows; // (the minibuffer covers the rest)
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *p = app.panes[i];
        s32 vis_w = MIN(p->w, app.scr.cols - p->x), vis_h = MIN(p->h, bottom - p->y);
        if (!p->image_count || vis_w <= 0 || vis_h <= 0)
        {
            continue;
        }
        for (s32 k = 0; k < p->image_count; k++)
        {
            const PaneImage *m = &p->imgs[k];
            const ImageTex *t = gui_image_texture(p, m);
            if (!t)
            {
                continue;
            }
            *arena_array_push(gui.arena, gui_frame_images, frame_image_count, frame_image_capacity) = (GlImage){
                .tex = t->tex,
                .tex_w = t->w,
                .tex_h = t->h,
                .x = (p->x + m->col) * cw + (s32)m->ox,
                .y = (p->y + m->row) * ch + (s32)m->oy,
                .w = (s32)m->w,
                .h = (s32)m->h,
                .sx = (f32)m->sx,
                .sy = (f32)m->sy,
                .sw = (f32)m->sw,
                .sh = (f32)m->sh,
                .clip_x = p->x * cw,
                .clip_y = p->y * ch,
                .clip_w = vis_w * cw,
                .clip_h = vis_h * ch,
                .above_text = m->layer == GHOSTTY_IMAGE_LAYER_ABOVE_TEXT,
            };
        }
    }
    s32 k = 0;
    for (s32 i = 0; i < image_texture_count; i++)
    {
        ImageTex *t = &gui_image_textures[i];
        Pane *p = t->used ? NULL : pane_by_gen(t->pane);
        if (!t->used && (!p || pane_image_gen(p, t->id) != t->gen))
        {
            gl_image_delete(t->tex);
        }
        else
        {
            gui_image_textures[k++] = *t;
        }
    }
    image_texture_count = k;
}

static void gui_images_free(void)
{ // (with the GL context current)
    for (s32 i = 0; i < image_texture_count; i++)
    {
        gl_image_delete(gui_image_textures[i].tex);
    }
    gui_image_textures = NULL, gui_frame_images = NULL; // (their memory goes with the window's arena)
    image_texture_count = image_texture_capacity = frame_image_count = frame_image_capacity = 0;
}
