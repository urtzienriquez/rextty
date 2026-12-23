// Images in a terminal: rextty draws text into the host terminal's grid, so the
// panes' images go to the host terminal too, with the Kitty graphics protocol.
// Each image is sent once (compressed); then its placements follow the panes,
// cut to their edges. They're redone only when something moved.

typedef struct
{
    u64 pane;  // the pane's gen (unique for the run)
    u32 id;    // the image's ID in that pane
    u64 gen;   // its pixels' generation
    u32 hid;   // its ID in the host terminal
    bool used; // placed this frame
} HostImage;

typedef struct
{
    u32 hid, pid;
} Placed;

// the run's: what the host has, and the placements of this frame and the one before
static Arena *host_image_arena;
static HostImage *host_images;
static s32 host_image_count, host_image_capacity;

static Placed *host_placed, *host_placed_before;
static s32 placed_count, was_count, placed_capacity, was_capacity;
static u32 host_image_next_id = 1;
static u64 host_image_last_signature;
static bool have_signature, ever_sent;

// images are on the host's screen (it mustn't scroll rows under them: they'd move with the text)
static bool host_images_shown(void)
{
    return was_count > 0; // (the last frame's placements, kept as was_count when it ended: what the host shows)
}

// send an image's pixels: RGB or RGBA (gray widened), zlib-compressed, in chunks
static bool host_image_transmit(Buffer *out, u32 hid, const ImagePixels *px)
{
    u64 n = (u64)px->w * px->h;
    bool alpha = px->format == GHOSTTY_KITTY_IMAGE_FORMAT_RGBA || px->format == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY_ALPHA;
    const u8 *raw = px->px;
    ArenaTemp scratch = scratch_begin(NULL);
    if (px->format == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY || px->format == GHOSTTY_KITTY_IMAGE_FORMAT_GRAY_ALPHA)
    {
        s32 in = alpha ? 2 : 1, outb = alpha ? 4 : 3;
        u8 *wide = arena_push(scratch.arena, n * (u64)outb);
        for (u64 i = 0; i < n; i++)
        {
            u8 g = px->px[i * in];
            wide[i * outb] = wide[i * outb + 1] = wide[i * outb + 2] = g;
            if (alpha)
            {
                wide[i * outb + 3] = px->px[i * in + 1];
            }
        }
        raw = wide;
    }
    u64 len = n * (alpha ? 4 : 3);
    uLongf zlen = compressBound(len);
    u8 *z = arena_push(scratch.arena, zlen);
    if (compress2(z, &zlen, raw, len, 1) != Z_OK)
    {
        scratch_end(scratch);
        return false;
    }
    const u64 chunk = 3072; // (4096 bytes of base64)
    for (u64 off = 0; off < zlen; off += chunk)
    {
        u64 m = MIN(chunk, (u64)zlen - off);
        bool last = off + m >= zlen;
        if (off == 0)
        {
            buffer_printf(out, "\x1b_Ga=t,t=d,f=%d,o=z,s=%u,v=%u,i=%u,q=2,m=%d;", alpha ? 32 : 24, px->w, px->h, hid,
                          last ? 0 : 1);
        }
        else
        {
            buffer_printf(out, "\x1b_Gm=%d;", last ? 0 : 1);
        }
        buffer_append_base64(out, z + off, m);
        buffer_append_text(out, "\x1b\\");
    }
    scratch_end(scratch);
    return true;
}

// the host's ID for a pane's image, sending it first if the host doesn't have it
static u32 host_image_show(Buffer *out, Pane *pane, const PaneImage *m)
{
    for (s32 i = 0; i < host_image_count; i++)
    {
        if (host_images[i].pane == pane->gen && host_images[i].id == m->id && host_images[i].gen == m->gen)
        {
            host_images[i].used = true;
            return host_images[i].hid;
        }
    }
    ImagePixels px;
    if (!pane_image_pixels(pane, m->id, &px))
    {
        return 0;
    }
    u32 hid = host_image_next_id++;
    if (!host_image_next_id)
    {
        host_image_next_id = 1;
    }
    if (!host_image_transmit(out, hid, &px))
    {
        return 0;
    }
    *arena_array_push(host_image_arena, host_images, host_image_count, host_image_capacity) =
        (HostImage){pane->gen, m->id, m->gen, hid, true};
    return hid;
}

static void host_image_add_placed(u32 hid, u32 pid)
{
    *arena_array_push(host_image_arena, host_placed, placed_count, placed_capacity) = (Placed){hid, pid};
}

static u64 host_image_hash(u64 h, u64 v)
{
    return (h ^ v) * 0x100000001b3ULL;
}

// what decides where images go: if it's unchanged, so are they
static u64 host_image_signature(s32 clip_bottom)
{
    u64 h = 0xcbf29ce484222325ULL;
    h = host_image_hash(h, images_serial), h = host_image_hash(h, (u64)app.scr.cols << 32 | (u32)app.scr.rows);
    h = host_image_hash(h, (u64)app.cell_w << 32 | (u32)app.cell_h), h = host_image_hash(h, (u64)clip_bottom);
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *pane = app.panes[i];
        if (!pane->image_count)
        {
            continue;
        }
        h = host_image_hash(h, pane->gen), h = host_image_hash(h, (u64)(u32)pane->x << 32 | (u32)pane->y);
        h = host_image_hash(h, (u64)(u32)pane->w << 32 | (u32)pane->h), h = host_image_hash(h, (u64)pane->z);
    }
    for (s32 i = 0; i < app.float_count; i++)
    {
        const FloatLayer *f = &app.floats[i];
        h = host_image_hash(h, (u64)(u32)f->x << 32 | (u32)f->y),
        h = host_image_hash(h, (u64)(u32)f->w << 32 | (u32)f->h);
    }
    for (s32 i = 0; i < app.overlay_count; i++)
    {
        const OverlayBox *b = &app.overlays[i];
        h = host_image_hash(h, (u64)(u32)b->x << 32 | (u32)b->y),
        h = host_image_hash(h, (u64)(u32)b->w << 32 | (u32)b->h);
    }
    return h;
}

// What covers a pane's images: the floats above it, and the boxes over everything (a
// message, the clue box). A visible rectangle (pane pixels) less those, in pieces.
typedef struct
{
    s64 x0, y0, x1, y1;
} Rect;
#define MAX_PIECES 32

static s32 host_image_subtract(Rect *r, s32 n, Rect c)
{
    Rect out[MAX_PIECES];
    s32 k = 0;
    for (s32 i = 0; i < n; i++)
    {
        Rect a = r[i];
        if (c.x1 <= a.x0 || c.x0 >= a.x1 || c.y1 <= a.y0 || c.y0 >= a.y1)
        { // (apart: as it is)
            if (k < MAX_PIECES)
            {
                out[k++] = a;
            }
            continue;
        }
        Rect parts[4] = {{a.x0, a.y0, a.x1, c.y0},                        // above
                         {a.x0, c.y1, a.x1, a.y1},                        // below
                         {a.x0, MAX(a.y0, c.y0), c.x0, MIN(a.y1, c.y1)},  // left
                         {c.x1, MAX(a.y0, c.y0), a.x1, MIN(a.y1, c.y1)}}; // right
        for (s32 j = 0; j < 4; j++)
        {
            if (parts[j].x0 < parts[j].x1 && parts[j].y0 < parts[j].y1 && k < MAX_PIECES)
            {
                out[k++] = parts[j];
            }
        }
    }
    memcpy(r, out, sizeof *out * (u64)k);
    return k;
}

static s32 host_image_uncovered(const Pane *pane, Rect vis, Rect *r, s32 cw, s32 ch)
{
    r[0] = vis;
    s32 n = 1;
    for (s32 i = 0; i < app.float_count && n; i++)
    {
        if (i + 1 <= pane->z)
        {
            continue; // (a float under it, or its own)
        }
        const FloatLayer *f = &app.floats[i];
        Rect c = {(s64)(f->x - pane->x) * cw, (s64)(f->y - pane->y) * ch, (s64)(f->x + f->w - pane->x) * cw,
                  (s64)(f->y + f->h - pane->y) * ch};
        n = host_image_subtract(r, n, c);
    }
    for (s32 i = 0; i < app.overlay_count && n; i++)
    {
        const OverlayBox *b = &app.overlays[i];
        Rect c = {(s64)(b->x - pane->x) * cw, (s64)(b->y - pane->y) * ch, (s64)(b->x + b->w - pane->x) * cw,
                  (s64)(b->y + b->h - pane->y) * ch};
        n = host_image_subtract(r, n, c);
    }
    return n;
}

// the host's z for a layer: below the cell backgrounds, below the text, above it
static s32 host_image_z(const PaneImage *m)
{
    const s32 below_bg = -1073741824;
    s32 z = m->z;
    switch (m->layer)
    {
        case GHOSTTY_IMAGE_LAYER_BELOW_BACKGROUND:
            return below_bg - 1 - (z < 0 ? 0 : MIN(z, 1000000));
        case GHOSTTY_IMAGE_LAYER_BELOW_TEXT:
            return z < 0 ? MAX(z, below_bg + 1) : -1;
        case GHOSTTY_IMAGE_LAYER_ABOVE_TEXT:
        case GHOSTTY_IMAGE_LAYER_MAX_VALUE:
            return MAX(z, 0);
    }
    return MAX(z, 0); // (a value from outside the enum)
}

// place every pane's images; repaint: the host screen was cleared (with them)
static void host_image_frame(Buffer *out, bool repaint)
{
    s32 cw = app.cell_w, ch = app.cell_h;
    s32 bottom = app.pick.on ? picker_top() : app.scr.rows; // (the minibuffer covers the rest)
    if (!host_image_arena)
    {
        host_image_arena = arena_create(16 * 1024);
    }
    if (repaint)
    {
        have_signature = false, was_count = 0;
    }
    u64 sig = host_image_signature(bottom);
    if (have_signature && sig == host_image_last_signature)
    {
        return;
    }
    have_signature = true, host_image_last_signature = sig;
    for (s32 i = 0; i < host_image_count; i++)
    {
        host_images[i].used = false;
    }
    placed_count = 0;
    u64 start = out->len;
    buffer_append_text(out, "\x1b"
                            "7");
    u32 pid = 0;
    for (s32 i = 0; cw > 0 && ch > 0 && i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        s32 vis_w = MIN(pane->w, app.scr.cols - pane->x), vis_h = MIN(pane->h, bottom - pane->y);
        if (!pane->image_count || vis_w <= 0 || vis_h <= 0 || pane->x < 0 || pane->y < 0)
        {
            continue;
        }
        s64 X1 = (s64)vis_w * cw, Y1 = (s64)vis_h * ch;
        for (s32 k = 0; k < pane->image_count; k++)
        {
            const PaneImage *m = &pane->imgs[k];
            s64 dx0 = (s64)m->col * cw + m->ox, dy0 = (s64)m->row * ch + m->oy;
            s64 dx1 = dx0 + m->w, dy1 = dy0 + m->h;
            Rect vis = {MAX(dx0, 0), MAX(dy0, 0), MIN(dx1, X1), MIN(dy1, Y1)};
            if (vis.x0 >= vis.x1 || vis.y0 >= vis.y1)
            {
                continue;
            }
            Rect pieces[MAX_PIECES];
            s32 npieces = host_image_uncovered(pane, vis, pieces, cw, ch);
            for (s32 q = 0; q < npieces; q++)
            {
                s64 cx0 = pieces[q].x0, cy0 = pieces[q].y0, cx1 = pieces[q].x1, cy1 = pieces[q].y1;
                // the part of the image that shows, in its own pixels
                f64 fx = (f64)m->sw / m->w, fy = (f64)m->sh / m->h;
                u32 sx = m->sx + (u32)((cx0 - dx0) * fx), sy = m->sy + (u32)((cy0 - dy0) * fy);
                u32 sw = (u32)MAX((cx1 - cx0) * fx + 0.5, 1), sh = (u32)MAX((cy1 - cy0) * fy + 0.5, 1);
                u32 hid = host_image_show(out, pane, m);
                if (!hid)
                {
                    continue;
                }
                s32 col = (s32)(cx0 / cw), row = (s32)(cy0 / ch), offx = (s32)(cx0 % cw), offy = (s32)(cy0 % ch);
                buffer_printf(out, "\x1b[%d;%dH\x1b_Ga=p,i=%u,p=%u,x=%u,y=%u,w=%u,h=%u,X=%d,Y=%d,z=%d,C=1,q=2",
                              pane->y + row + 1, pane->x + col + 1, hid, ++pid, sx, sy, sw, sh, offx, offy,
                              host_image_z(m));
                s64 dw = cx1 - cx0, dh = cy1 - cy0;
                if (dw != sw || dh != sh) // (scaled: the host fits it to whole cells)
                {
                    buffer_printf(out, ",c=%d,r=%d", (s32)MAX((offx + dw + cw / 2) / cw, 1),
                                  (s32)MAX((offy + dh + ch / 2) / ch, 1));
                }
                buffer_append_text(out, "\x1b\\");
                host_image_add_placed(hid, pid);
            }
        }
    }
    // take away the placements of the last frame that weren't redone
    for (s32 i = 0; i < was_count; i++)
    {
        bool kept = false;
        for (s32 j = 0; j < placed_count && !kept; j++)
        {
            kept = host_placed[j].hid == host_placed_before[i].hid && host_placed[j].pid == host_placed_before[i].pid;
        }
        if (!kept)
        {
            buffer_printf(out, "\x1b_Ga=d,d=i,i=%u,p=%u,q=2\x1b\\", host_placed_before[i].hid,
                          host_placed_before[i].pid);
        }
    }
    // and the images nothing can show again: their pane, image or pixels are gone
    s32 k = 0;
    for (s32 i = 0; i < host_image_count; i++)
    {
        HostImage *h = &host_images[i];
        Pane *pane = h->used ? NULL : pane_by_gen(h->pane);
        bool stale = !h->used && (!pane || !pane_image_exists(pane, h->id) || pane_image_gen(pane, h->id) != h->gen);
        if (stale)
        {
            buffer_printf(out, "\x1b_Ga=d,d=I,i=%u,q=2\x1b\\", h->hid);
        }
        else
        {
            host_images[k++] = *h;
        }
    }
    host_image_count = k;
    Placed *t = host_placed_before;
    s32 tc = was_capacity;
    host_placed_before = host_placed, was_count = placed_count, was_capacity = placed_capacity;
    host_placed = t, placed_capacity = tc, placed_count = 0;
    if (out->len == start + 2)
    {
        out->len = start, out->p[start] = 0; // (nothing to say)
    }
    else
    {
        buffer_append_text(out, "\x1b"
                                "8"),
            ever_sent = true;
    }
}

// at the end: the host forgets every image rextty sent
static void host_image_finish(Buffer *out)
{
    if (ever_sent)
    {
        buffer_append_text(out, "\x1b_Ga=d,d=A,q=2\x1b\\");
    }
    arena_release(host_image_arena);
    host_image_arena = NULL;
    host_images = NULL, host_placed = host_placed_before = NULL;
    host_image_count = placed_count = was_count = host_image_capacity = placed_capacity = was_capacity = 0;
    ever_sent = have_signature = false;
}
