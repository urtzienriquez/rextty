// Fonts for the window: fontconfig finds them, FreeType draws the glyphs into atlases, HarfBuzz shapes runs, and
// box drawing is drawn by hand.

#define MAX_FACES 127 // (FallbackSlot.face is an s8. Text in every script needs more than 32)
#define ATLAS_START 1024
#define MAX_ATLAS 8192

typedef struct
{
    FT_Face ft;
    hb_font_t *hb;
    char path[512];
    s32 index;
    bool synth_bold, synth_italic;
    bool color; // a color (emoji) font
    f64 scale;  // for fixed-size bitmap fonts: their bitmaps are scaled by this
} Face;

typedef struct
{
    u64 key; // 0: empty
    Glyph g;
} Slot;

// A run already shaped, as Ghostty keeps them (font/shaper/Cache.zig): a call to HarfBuzz costs a few microseconds and
// more with length, and the same runs come back all the time (a pane that dims, a tab gone back to, scrolling). The
// whole key is kept and compared: a hit is the same run. The keys and glyphs are in an arena of their own, which
// starts again when it is full.
#define RUN_SLOTS 8192             // one slot per hash, a newer run takes it
#define RUN_BYTES_MAX (8ull << 20) // of keys and glyphs kept (about 2000 full rows of 120 cells)
typedef struct
{
    u64 hash; // 0: empty
    s32 face, count, glyph_count;
    u32 *cps, *clusters;
    ShapedGlyph *glyphs;
} RunSlot;

typedef struct
{
    u32 key; // codepoint << 2 | style, + 1 (0: empty)
    s8 face;
} FallbackSlot;

static struct
{
    FT_Library lib;
    Face faces[MAX_FACES];
    s32 face_count;
    f64 px; // pixels per em
    f64 points, scale;
    Metrics m;
    Atlas atlas[2];
    Slot *cache; // glyphs, open addressing
    u64 cache_count, cache_capacity;
    FallbackSlot *fallback; // codepoint and style -> face, open addressing (a screen of CJK asks for hundreds a frame)
    u64 fallback_count, fallback_capacity;
    FcCharSet
        *installed[2]; // what the installed text and color fonts have (font_is_installed), from the first asked for
    hb_buffer_t *buf;
    hb_feature_t features[16]; // the configured ones, given to every shaping (font_set_features)
    s32 feature_count;
    RunSlot *runs;    // runs already shaped (font_shape), RUN_SLOTS of them, from the first shaping
    Arena *run_arena; // their keys and glyphs: until it is full, or the features change (font_runs_forget)
    u64 run_bytes;    // in it
    Arena *arena;     // from font_init to font_free: the atlases, the glyph cache, the fallbacks
} font_state;

// ---------------------------------------------------------------------------
// the atlas: shelves, growing when full

static void font_atlas_init(Atlas *a, s32 bpp)
{
    a->size = ATLAS_START;
    a->bpp = bpp;
    a->data = arena_push(font_state.arena, (u64)a->size * (u64)a->size * (u64)bpp);
    a->x = a->y = 1;
    a->row_h = 0;
    a->dirty = a->grew = true;
}

static bool font_atlas_grow(Atlas *a)
{
    if (a->size >= MAX_ATLAS)
    {
        return false;
    }
    s32 n = a->size * 2;
    u8 *d = arena_push(font_state.arena, (u64)n * (u64)n * (u64)a->bpp); // (the old one stays: a fraction of it)
    for (s32 y = 0; y < a->size; y++)
    {
        memcpy(d + (u64)y * (u64)n * (u64)a->bpp, a->data + (u64)y * (u64)a->size * (u64)a->bpp,
               (u64)a->size * (u64)a->bpp);
    }
    a->data = d;
    a->size = n;
    a->grew = a->dirty = true;
    return true;
}

// room for w x h (with a pixel of space around it): the top-left corner, or false
static bool font_atlas_reserve(Atlas *a, s32 w, s32 h, s32 *ox, s32 *oy)
{
    for (;;)
    {
        if (a->x + w + 1 > a->size)
        { // next shelf
            a->y += a->row_h + 1;
            a->x = 1;
            a->row_h = 0;
        }
        if (a->y + h + 1 <= a->size && a->x + w + 1 <= a->size)
        {
            break;
        }
        if (!font_atlas_grow(a))
        {
            return false;
        }
    }
    *ox = a->x;
    *oy = a->y;
    a->x += w + 1;
    if (h > a->row_h)
    {
        a->row_h = h;
    }
    a->dirty = true;
    return true;
}

// copy a w x h bitmap (pitch bytes per row, a->bpp bytes per pixel) into the atlas
static bool font_atlas_put(Atlas *a, const u8 *src, s32 w, s32 h, s32 pitch, Glyph *g)
{
    s32 x, y;
    if (w <= 0 || h <= 0)
    {
        g->w = g->h = 0;
        return true;
    }
    if (!font_atlas_reserve(a, w, h, &x, &y))
    {
        return false;
    }
    for (s32 r = 0; r < h; r++)
    {
        memcpy(a->data + ((u64)(y + r) * (u64)a->size + (u64)x) * (u64)a->bpp, src + (u64)r * (u64)pitch,
               (u64)w * (u64)a->bpp);
    }
    g->x = (u16)x;
    g->y = (u16)y;
    g->w = (u16)w;
    g->h = (u16)h;
    return true;
}

// ---------------------------------------------------------------------------
// the glyph cache

static u64 font_hash64(u64 k)
{
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    return k ^ (k >> 33);
}

static Glyph *font_cache_find(u64 key)
{
    if (!font_state.cache_capacity)
    {
        return NULL;
    }
    for (u64 i = font_hash64(key) & (font_state.cache_capacity - 1);; i = (i + 1) & (font_state.cache_capacity - 1))
    {
        if (font_state.cache[i].key == key)
        {
            return &font_state.cache[i].g;
        }
        if (!font_state.cache[i].key)
        {
            return NULL;
        }
    }
}

static void font_cache_put(u64 key, Glyph g)
{
    if ((font_state.cache_count + 1) * 4 > font_state.cache_capacity * 3)
    { // keep it under 3/4 full
        u64 n = font_state.cache_capacity ? font_state.cache_capacity * 2 : 4096;
        Slot *old = font_state.cache;
        u64 oldn = font_state.cache_capacity;
        font_state.cache = arena_push_array(font_state.arena, Slot, n);
        font_state.cache_capacity = n;
        font_state.cache_count = 0;
        for (u64 i = 0; i < oldn; i++)
        {
            if (old[i].key)
            {
                font_cache_put(old[i].key, old[i].g);
            }
        }
    }
    u64 i = font_hash64(key) & (font_state.cache_capacity - 1);
    while (font_state.cache[i].key && font_state.cache[i].key != key)
    {
        i = (i + 1) & (font_state.cache_capacity - 1);
    }
    if (!font_state.cache[i].key)
    {
        font_state.cache_count++;
    }
    font_state.cache[i].key = key;
    font_state.cache[i].g = g;
}

// keys: the kind in the top byte, so glyphs, sprites and decorations never collide
#define KEY_GLYPH(face, gid) ((1ULL << 56) | ((u64)(face) << 32) | (u64)(gid))
#define KEY_SPRITE(cp, cells) ((2ULL << 56) | ((u64)(cells) << 32) | (u64)(cp))
#define KEY_DECO(kind, cells) ((3ULL << 56) | ((u64)(cells) << 32) | (u64)(kind))

// ---------------------------------------------------------------------------
// faces

static s32 font_face_open(const char *path, s32 index, bool synth_bold, bool synth_italic)
{
    for (s32 i = 0; i < font_state.face_count; i++)
    {
        if (font_state.faces[i].index == index && !strcmp(font_state.faces[i].path, path) &&
            font_state.faces[i].synth_bold == synth_bold && font_state.faces[i].synth_italic == synth_italic)
        {
            return i;
        }
    }
    if (font_state.face_count >= MAX_FACES)
    {
        return -1;
    }
    FT_Face ft;
    if (FT_New_Face(font_state.lib, path, index, &ft))
    {
        return -1;
    }
    Face *f = &font_state.faces[font_state.face_count];
    *f = (Face){.ft = ft, .index = index, .synth_bold = synth_bold, .synth_italic = synth_italic, .scale = 1};
    snprintf(f->path, sizeof f->path, "%s", path);
    f->color = FT_HAS_COLOR(ft);
    if (FT_IS_SCALABLE(ft))
    {
        FT_Set_Char_Size(ft, 0, (FT_F26Dot6)lround(font_state.px * 64), 72, 72); // (px given as points at 72 dpi)
    }
    else if (ft->num_fixed_sizes > 0)
    { // a bitmap font (color emoji): the size nearest to a cell, scaled
        s32 best = 0;
        for (s32 i = 1; i < ft->num_fixed_sizes; i++)
        {
            if (abs(ft->available_sizes[i].height - font_state.m.cell_h) <
                abs(ft->available_sizes[best].height - font_state.m.cell_h))
            {
                best = i;
            }
        }
        FT_Select_Size(ft, best);
        f64 h = ft->size->metrics.height / 64.0;
        f->scale = h > 0 ? (font_state.m.cell_h ? font_state.m.cell_h : font_state.px) / h : 1;
    }
    else
    {
        FT_Done_Face(ft);
        return -1;
    }
    if (synth_italic)
    {
        FT_Matrix shear = {0x10000, (FT_Fixed)(0.2 * 0x10000), 0, 0x10000}; // ~12 degrees, like Ghostty
        FT_Set_Transform(ft, &shear, NULL);
    }
    f->hb = hb_ft_font_create_referenced(ft);
    hb_ft_font_set_load_flags(f->hb, f->color ? FT_LOAD_COLOR : FT_LOAD_TARGET_LIGHT);
    return font_state.face_count++;
}

// the file fontconfig picks for family in a style: path/index, and whether it
// really is that style (false: we have to fake bold/italic)
static bool font_fontconfig_pick(const char *family, s32 style, char *path, u64 n, s32 *index, bool *is_bold,
                                 bool *is_italic)
{
    FcPattern *pat = FcPatternCreate();
    FcPatternAddString(pat, FC_FAMILY, (const FcChar8 *)(family && *family ? family : "monospace"));
    FcPatternAddInteger(pat, FC_SPACING, FC_MONO);
    if (style & STYLE_BOLD)
    {
        FcPatternAddInteger(pat, FC_WEIGHT, FC_WEIGHT_BOLD);
    }
    if (style & STYLE_ITALIC)
    {
        FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ITALIC);
    }
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    FcPatternDestroy(pat);
    if (!m)
    {
        return false;
    }
    FcChar8 *file = NULL;
    s32 idx = 0, weight = FC_WEIGHT_REGULAR, slant = FC_SLANT_ROMAN;
    bool ok = FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch;
    FcPatternGetInteger(m, FC_INDEX, 0, &idx);
    FcPatternGetInteger(m, FC_WEIGHT, 0, &weight);
    FcPatternGetInteger(m, FC_SLANT, 0, &slant);
    if (ok)
    {
        snprintf(path, n, "%s", (const char *)file);
    }
    *index = idx;
    *is_bold = weight >= FC_WEIGHT_DEMIBOLD;
    *is_italic = slant != FC_SLANT_ROMAN;
    FcPatternDestroy(m);
    return ok;
}

// Ghostty's cell metrics (src/font/Metrics.zig) from the primary face
static void font_calc_metrics(FT_Face ft)
{
    f64 upm = ft->units_per_EM ? ft->units_per_EM : 1000;
    f64 ppu = font_state.px / upm;
    TT_HoriHeader *hhea = FT_Get_Sfnt_Table(ft, FT_SFNT_HHEA);
    TT_OS2 *os2 = FT_Get_Sfnt_Table(ft, FT_SFNT_OS2);
    TT_Postscript *post = FT_Get_Sfnt_Table(ft, FT_SFNT_POST);
    f64 ascent, descent, gap;
    if (os2 && os2->version != 0xFFFF && (os2->fsSelection & (1 << 7)))
    { // USE_TYPO_METRICS
        ascent = os2->sTypoAscender * ppu, descent = os2->sTypoDescender * ppu, gap = os2->sTypoLineGap * ppu;
    }
    else if (hhea && (hhea->Ascender || hhea->Descender))
    {
        ascent = hhea->Ascender * ppu, descent = hhea->Descender * ppu, gap = hhea->Line_Gap * ppu;
    }
    else if (os2 && os2->version != 0xFFFF)
    {
        ascent = os2->sTypoAscender * ppu, descent = os2->sTypoDescender * ppu, gap = os2->sTypoLineGap * ppu;
    }
    else
    {
        ascent = ft->size->metrics.ascender / 64.0, descent = ft->size->metrics.descender / 64.0, gap = 0;
    }
    // the cell's width: the widest printable ASCII advance
    f64 width = 0;
    for (FT_ULong c = 32; c < 127; c++)
    {
        FT_UInt gid = FT_Get_Char_Index(ft, c);
        if (gid && !FT_Load_Glyph(ft, gid, FT_LOAD_TARGET_LIGHT))
        {
            width = fmax(width, ft->glyph->advance.x / 64.0);
        }
    }
    if (width <= 0)
    {
        width = font_state.px / 2;
    }
    f64 face_h = ascent - descent + gap;
    s32 cell_w = (s32)lround(width), cell_h = (s32)lround(face_h);
    f64 face_baseline = gap / 2 - descent;
    s32 baseline = (s32)lround(face_baseline - (cell_h - face_h) / 2);
    s32 top_to_baseline = cell_h - baseline;
    f64 ul_thick = post && post->underlineThickness ? post->underlineThickness * ppu : font_state.px / 14;
    f64 ul_pos = post && post->underlinePosition ? post->underlinePosition * ppu : -font_state.px / 10;
    f64 st_thick = os2 && os2->version != 0xFFFF && os2->yStrikeoutSize ? os2->yStrikeoutSize * ppu : ul_thick;
    f64 st_pos =
        os2 && os2->version != 0xFFFF && os2->yStrikeoutPosition ? os2->yStrikeoutPosition * ppu : (ascent * 0.3);
    font_state.m.cell_w = cell_w > 0 ? cell_w : 1;
    font_state.m.cell_h = cell_h > 0 ? cell_h : 1;
    font_state.m.baseline = baseline;
    font_state.m.ul_thick = (s32)fmax(1, ceil(ul_thick));
    font_state.m.ul_pos = (s32)lround(top_to_baseline - ul_pos);
    font_state.m.st_thick = (s32)fmax(1, ceil(st_thick));
    font_state.m.st_pos = (s32)lround(top_to_baseline - st_pos - st_thick / 2); // (its top edge)
    font_state.m.box_thick = font_state.m.ul_thick;
    if (font_state.m.ul_pos + font_state.m.ul_thick > font_state.m.cell_h)
    {
        font_state.m.ul_pos = font_state.m.cell_h - font_state.m.ul_thick;
    }
}

static s32 font_init(const char *family, f64 points, f64 scale)
{
    font_free();
    font_state.arena = arena_create(1 << 20);
    if (FT_Init_FreeType(&font_state.lib))
    {
        fail("can't start FreeType");
        return -1;
    }
    if (!FcInit())
    {
        fail("can't start fontconfig");
        return -1;
    }
    font_state.points = points;
    font_state.scale = scale;
    font_state.px = points * 96.0 * scale / 72.0; // (Ghostty: 96 dpi on Linux, times the display's scale)
    for (s32 s = 0; s < 4; s++)
    {
        char path[512];
        s32 idx = 0;
        bool b = false, it = false;
        if (!font_fontconfig_pick(family, s, path, sizeof path, &idx, &b, &it))
        {
            fail("no font for '%s'", family && *family ? family : "monospace");
            return -1;
        }
        s32 f = font_face_open(path, idx, (s & STYLE_BOLD) && !b, (s & STYLE_ITALIC) && !it);
        if (f < 0)
        {
            fail("can't open %.200s", path);
            return -1;
        }
        if (s == 0)
        {
            font_calc_metrics(font_state.faces[f].ft);
        }
        if (f != s)
        { // (the same face for two styles: keep faces[s] meaning style s)
            if (font_state.face_count > 4 || f >= 4)
            {
                fail("fonts out of order");
                return -1;
            }
            font_state.faces[font_state.face_count] = font_state.faces[f]; // share it
            font_state.faces[font_state.face_count].hb = hb_font_reference(font_state.faces[f].hb);
            FT_Reference_Face(font_state.faces[f].ft);
            font_state.face_count++;
        }
    }
    font_atlas_init(&font_state.atlas[ATLAS_GRAY], 1);
    font_atlas_init(&font_state.atlas[ATLAS_COLOR], 4);
    font_state.buf = hb_buffer_create();
    LOG("font: %s %.1fpt at %.2fx: %.2fpx, cell %dx%d, baseline %d", font_state.faces[0].path, points, scale,
        font_state.px, font_state.m.cell_w, font_state.m.cell_h, font_state.m.baseline);
    return 0;
}

// the runs already shaped go: their arena is full, or their features changed
static void font_runs_forget(void)
{
    arena_release(font_state.run_arena); // (NULL: nothing)
    font_state.run_arena = NULL;
    font_state.run_bytes = 0;
    if (font_state.runs)
    {
        memset(font_state.runs, 0, RUN_SLOTS * sizeof *font_state.runs);
    }
}

static void font_free(void)
{
    for (s32 i = 0; i < font_state.face_count; i++)
    {
        hb_font_destroy(font_state.faces[i].hb);
        FT_Done_Face(font_state.faces[i].ft);
    }
    if (font_state.buf)
    {
        hb_buffer_destroy(font_state.buf);
    }
    font_runs_forget();
    for (s32 i = 0; i < 2 && font_state.installed[i]; i++)
    {
        FcCharSetDestroy(font_state.installed[i]);
    }
    arena_release(font_state.arena);
    if (font_state.lib)
    {
        FT_Done_FreeType(font_state.lib);
    }
    memset(&font_state, 0, sizeof font_state);
}

// at the end of the program: the fonts, and fontconfig's caches (so leak checkers see nothing). Not in font_free:
// font_init runs again on a zoom or a scale change, and fontconfig's state is the whole process's (GTK's too)
static void font_finish(void)
{
    font_free();
    FcFini();
}

static const Metrics *font_metrics(void)
{
    return &font_state.m;
}
static Atlas *font_atlas(s32 which)
{
    return &font_state.atlas[which];
}

// ---------------------------------------------------------------------------
// which face draws a codepoint

static bool font_is_sprite(u32 cp)
{
    return (cp >= 0x2500 && cp <= 0x259F) || (cp >= 0xE0B0 && cp <= 0xE0B7) || cp == 0xE0BA || cp == 0xE0BC ||
           cp == 0xE0B8 || cp == 0xE0BE;
}

// drawn as emoji when nothing asks otherwise: Unicode's Emoji_Presentation, as Ghostty decides it (⚡ is, ⚠ isn't:
// it's a text symbol, drawn in the text's color)
static bool font_is_emoji(u32 cp)
{
    s32 low = 0, high = (s32)array_count(emoji_presentation) - 1;
    while (low <= high)
    {
        s32 middle = (low + high) / 2;
        if (cp < emoji_presentation[middle].first)
        {
            high = middle - 1;
        }
        else if (cp > emoji_presentation[middle].last)
        {
            low = middle + 1;
        }
        else
        {
            return true;
        }
    }
    return false;
}

// whether a cell's codepoints are drawn as emoji: VS15 after the first asks for text, VS16 or a skin tone (UTS #51,
// 2.4) for emoji; else the first codepoint's default
static bool font_presentation_is_emoji(const u32 *cps, s32 count)
{
    for (s32 i = 1; i < count; i++)
    {
        if (cps[i] == 0xFE0E)
        {
            return false;
        }
        if (cps[i] == 0xFE0F || (cps[i] >= 0x1F3FB && cps[i] <= 0x1F3FF))
        {
            return true;
        }
    }
    return count > 0 && font_is_emoji(cps[0]);
}

// a face that has cp in the presentation asked for: a color glyph for an emoji, a plain one for text (the color
// emoji font has ⚠ too, but as text it comes from a text font, as in Ghostty)
static s32 font_fallback_search(u32 cp, s32 style, bool emoji)
{
    FcPattern *pat = FcPatternCreate();
    FcCharSet *cs = FcCharSetCreate();
    FcCharSetAddChar(cs, cp);
    FcPatternAddCharSet(pat, FC_CHARSET, cs);
    if (emoji)
    {
        FcPatternAddBool(pat, FC_COLOR, FcTrue);
    }
    else
    {
        FcPatternAddString(pat, FC_FAMILY, (const FcChar8 *)"monospace");
    }
    if (style & STYLE_BOLD)
    {
        FcPatternAddInteger(pat, FC_WEIGHT, FC_WEIGHT_BOLD);
    }
    if (style & STYLE_ITALIC)
    {
        FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ITALIC);
    }
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcFontSet *set = FcFontSort(NULL, pat, FcFalse, NULL, &res);
    FcPatternDestroy(pat);
    FcCharSetDestroy(cs);
    s32 face = -1;
    for (s32 i = 0; set && i < set->nfont && face < 0; i++)
    {
        FcCharSet *have = NULL;
        FcChar8 *file = NULL;
        s32 idx = 0;
        FcBool color = FcFalse;
        if (FcPatternGetCharSet(set->fonts[i], FC_CHARSET, 0, &have) != FcResultMatch || !FcCharSetHasChar(have, cp))
        {
            continue;
        }
        if (FcPatternGetBool(set->fonts[i], FC_COLOR, 0, &color) == FcResultMatch && (color == FcTrue) != emoji)
        {
            continue;
        }
        if (FcPatternGetString(set->fonts[i], FC_FILE, 0, &file) != FcResultMatch)
        {
            continue;
        }
        FcPatternGetInteger(set->fonts[i], FC_INDEX, 0, &idx);
        s32 f = font_face_open((const char *)file, idx, false, false);
        if (f >= 0 && font_state.faces[f].color == emoji && FT_Get_Char_Index(font_state.faces[f].ft, cp))
        {
            face = f;
        }
    }
    if (set)
    {
        FcFontSetDestroy(set);
    }
    return face;
}

// a fallback face already open that has cp, as Ghostty looks first (asking fontconfig takes about a millisecond, so
// a screen of new CJK text stalled for half a second): a color face for an emoji, a text face for the rest
static s32 font_fallback_loaded(u32 cp, bool emoji)
{
    for (s32 i = 4; i < font_state.face_count; i++) // (0 to 3: the configured font's styles, asked already)
    {
        if (font_state.faces[i].color == emoji && FT_Get_Char_Index(font_state.faces[i].ft, cp))
        {
            return i;
        }
    }
    return -1;
}

// Some installed font has cp, a color one for an emoji. A search takes fontconfig some milliseconds: for characters
// that no font has, a small file of them held one frame for half a minute.
static bool font_is_installed(u32 cp, bool emoji)
{
    if (!font_state.installed[0])
    {
        font_state.installed[0] = FcCharSetCreate(), font_state.installed[1] = FcCharSetCreate();
        static const FcSetName names[] = {FcSetSystem, FcSetApplication};
        for (u64 i = 0; i < array_count(names); i++)
        {
            FcFontSet *set = FcConfigGetFonts(NULL, names[i]);
            for (s32 j = 0; set && j < set->nfont; j++)
            {
                FcCharSet *have = NULL;
                FcBool color = FcFalse;
                bool says = FcPatternGetBool(set->fonts[j], FC_COLOR, 0, &color) == FcResultMatch;
                bool has = FcPatternGetCharSet(set->fonts[j], FC_CHARSET, 0, &have) == FcResultMatch;
                for (s32 k = 0; k < 2 && has; k++)
                {
                    if (!says || (color == FcTrue) == k) // (as font_fallback_search takes them)
                    {
                        FcCharSetMerge(font_state.installed[k], have, NULL);
                    }
                }
            }
        }
    }
    return FcCharSetHasChar(font_state.installed[emoji], cp);
}

static void font_fallback_put(u32 key, s32 face)
{
    if ((font_state.fallback_count + 1) * 4 > font_state.fallback_capacity * 3)
    { // keep it under 3/4 full
        u64 capacity = font_state.fallback_capacity ? font_state.fallback_capacity * 2 : 1024;
        FallbackSlot *old = font_state.fallback;
        u64 old_capacity = font_state.fallback_capacity;
        font_state.fallback = arena_push_array(font_state.arena, FallbackSlot, capacity);
        font_state.fallback_capacity = capacity;
        font_state.fallback_count = 0;
        for (u64 i = 0; i < old_capacity; i++)
        {
            if (old[i].key)
            {
                font_fallback_put(old[i].key, old[i].face);
            }
        }
    }
    u64 i = font_hash64(key) & (font_state.fallback_capacity - 1);
    while (font_state.fallback[i].key)
    {
        i = (i + 1) & (font_state.fallback_capacity - 1);
    }
    font_state.fallback[i].key = key;
    font_state.fallback[i].face = (s8)face;
    font_state.fallback_count++;
}

// the face that draws cp in a style, as text or as emoji (font_presentation_is_emoji). The configured font is asked
// first, whatever the presentation, as Ghostty does, unless the cell asks for emoji itself (VS16: its faces have no
// color glyphs); fallbacks must match it.
static s32 font_face_for(u32 cp, s32 style, bool emoji)
{
    if (font_is_sprite(cp))
    {
        return FACE_SPRITE;
    }
    style &= 3;
    bool explicit_emoji = emoji && !font_is_emoji(cp);
    if (!explicit_emoji && FT_Get_Char_Index(font_state.faces[style].ft, cp))
    {
        return style;
    }
    if (!explicit_emoji && style && FT_Get_Char_Index(font_state.faces[0].ft, cp))
    {
        return 0;
    }
    u32 key = ((cp << 1 | (u32)emoji) << 2 | (u32)style) + 1; // (21 bits of codepoint: it fits)
    if (font_state.fallback_capacity)
    {
        for (u64 i = font_hash64(key) & (font_state.fallback_capacity - 1); font_state.fallback[i].key;
             i = (i + 1) & (font_state.fallback_capacity - 1))
        {
            if (font_state.fallback[i].key == key)
            {
                return font_state.fallback[i].face;
            }
        }
    }
    s32 f = font_fallback_loaded(cp, emoji);
    s32 room = MAX_FACES - font_state.face_count - (emoji ? 0 : 1); // (the last place is for the emoji font)
    if (f < 0 && room > 0 && font_is_installed(cp, emoji))
    {
        f = font_fallback_search(cp, style, emoji);
    }
    if (f < 0)
    {
        f = style; // (nothing has it: the primary face draws its "missing" box)
    }
    font_fallback_put(key, f);
    return f;
}

// ---------------------------------------------------------------------------
// drawing a glyph

// scale a premultiplied RGBA bitmap down (or up) with a box filter
static u8 *font_scale_rgba(Arena *arena, const u8 *src, s32 w, s32 h, s32 pitch, s32 nw, s32 nh)
{
    u8 *dst = arena_push(arena, (u64)nw * (u64)nh * 4);
    for (s32 y = 0; y < nh; y++)
    {
        s32 y0 = y * h / nh, y1 = MAX(y0 + 1, (y + 1) * h / nh);
        for (s32 x = 0; x < nw; x++)
        {
            s32 x0 = x * w / nw, x1 = MAX(x0 + 1, (x + 1) * w / nw);
            u32 sum[4] = {0}, n = 0;
            for (s32 sy = y0; sy < y1 && sy < h; sy++)
            {
                for (s32 sx = x0; sx < x1 && sx < w; sx++, n++)
                {
                    for (s32 c = 0; c < 4; c++)
                    {
                        sum[c] += src[(u64)sy * (u64)pitch + (u64)sx * 4 + (u64)c];
                    }
                }
            }
            for (s32 c = 0; c < 4 && n; c++)
            {
                dst[((u64)y * (u64)nw + (u64)x) * 4 + (u64)c] = (u8)(sum[c] / n);
            }
        }
    }
    return dst;
}

static Glyph font_render_glyph(s32 face, u32 gid)
{
    Glyph g = {0};
    Face *f = &font_state.faces[face];
    FT_Int32 flags = f->color ? (FT_LOAD_COLOR | FT_LOAD_DEFAULT) : FT_LOAD_TARGET_LIGHT;
    if (FT_Load_Glyph(f->ft, gid, flags))
    {
        return g;
    }
    FT_GlyphSlot s = f->ft->glyph;
    if (f->synth_bold && s->format == FT_GLYPH_FORMAT_OUTLINE)
    {
        FT_Pos strength = FT_MulFix(f->ft->units_per_EM, f->ft->size->metrics.y_scale) / 32; // (a little, like Ghostty)
        FT_Outline_EmboldenXY(&s->outline, strength, 0);
    }
    if (s->format != FT_GLYPH_FORMAT_BITMAP && FT_Render_Glyph(s, FT_RENDER_MODE_LIGHT))
    {
        return g;
    }
    FT_Bitmap *bm = &s->bitmap;
    s32 w = (s32)bm->width, h = (s32)bm->rows;
    if (bm->pixel_mode == FT_PIXEL_MODE_BGRA)
    {
        ArenaTemp scratch = scratch_begin(NULL);
        u8 *rgba = arena_push(scratch.arena, (u64)w * (u64)h * 4 + 1);
        for (s32 y = 0; y < h; y++)
        {
            for (s32 x = 0; x < w; x++)
            {
                const u8 *p = bm->buffer + (u64)y * (u64)abs(bm->pitch) + (u64)x * 4;
                u8 *q = rgba + ((u64)y * (u64)w + (u64)x) * 4;
                q[0] = p[2], q[1] = p[1], q[2] = p[0], q[3] = p[3];
            }
        }
        s32 nw = w, nh = h;
        f64 sc = f->scale;
        if (h > font_state.m.cell_h)
        {
            sc = fmin(sc, (f64)font_state.m.cell_h / h);
        }
        if (w * sc > 2 * font_state.m.cell_w)
        {
            sc = fmin(sc, 2.0 * font_state.m.cell_w / w);
        }
        if (sc != 1)
        {
            nw = MAX(1, (s32)lround(w * sc));
            nh = MAX(1, (s32)lround(h * sc));
            rgba = font_scale_rgba(scratch.arena, rgba, w, h, w * 4, nw, nh);
        }
        g.atlas = ATLAS_COLOR;
        if (!font_atlas_put(&font_state.atlas[ATLAS_COLOR], rgba, nw, nh, nw * 4, &g))
        {
            g.w = 0;
        }
        scratch_end(scratch);
        g.left = (s16)lround(s->bitmap_left * sc);
        g.top = (s16)((font_state.m.cell_h + nh) / 2); // (centered in the cell)
        return g;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    const u8 *src = bm->buffer;
    s32 pitch = abs(bm->pitch);
    if (bm->pixel_mode == FT_PIXEL_MODE_MONO)
    { // 1 bit per pixel -> 8
        u8 *gray = arena_push(scratch.arena, (u64)w * (u64)h + 1);
        for (s32 y = 0; y < h; y++)
        {
            for (s32 x = 0; x < w; x++)
            {
                gray[(u64)y * (u64)w + (u64)x] =
                    (bm->buffer[(u64)y * (u64)pitch + (u64)(x >> 3)] >> (7 - (x & 7))) & 1 ? 255 : 0;
            }
        }
        src = gray;
        pitch = w;
    }
    else if (bm->pixel_mode != FT_PIXEL_MODE_GRAY)
    {
        scratch_end(scratch);
        return g;
    }
    g.atlas = ATLAS_GRAY;
    if (!font_atlas_put(&font_state.atlas[ATLAS_GRAY], src, w, h, pitch, &g))
    {
        g.w = 0;
    }
    scratch_end(scratch);
    g.left = (s16)s->bitmap_left;
    g.top = (s16)(s->bitmap_top + font_state.m.baseline);
    return g;
}

static Glyph font_glyph_get(s32 face, u32 gid)
{
    u64 key = KEY_GLYPH(face, gid);
    Glyph *c = font_cache_find(key);
    if (c)
    {
        return *c;
    }
    Glyph g = font_render_glyph(face, gid);
    font_cache_put(key, g);
    return g;
}

// a run shaped by HarfBuzz
static s32 font_shape_uncached(s32 face, const u32 *cps, const u32 *clusters, s32 n, ShapedGlyph *out, s32 cap)
{
    hb_buffer_clear_contents(font_state.buf);
    for (s32 i = 0; i < n; i++)
    {
        hb_buffer_add(font_state.buf, cps[i], clusters[i]);
    }
    hb_buffer_set_content_type(font_state.buf, HB_BUFFER_CONTENT_TYPE_UNICODE);
    hb_buffer_set_direction(font_state.buf, HB_DIRECTION_LTR); // (the terminal decides where things go)
    hb_buffer_guess_segment_properties(font_state.buf);
    hb_shape(font_state.faces[face].hb, font_state.buf, font_state.features, (u32)font_state.feature_count);
    u32 len = 0;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(font_state.buf, &len);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(font_state.buf, &len);
    s32 out_n = 0;
    f64 pen = 0; // since the start of the current cluster's cell
    u32 cluster = UINT32_MAX;
    for (u32 i = 0; i < len && out_n < cap; i++)
    {
        if (info[i].cluster != cluster)
        { // a new cell: start at its left edge (no drift from odd advances)
            cluster = info[i].cluster;
            pen = 0;
        }
        f64 sc = font_state.faces[face].scale;
        Glyph g = font_glyph_get(face, info[i].codepoint);
        if (g.w)
        {
            out[out_n].cell = (s32)cluster;
            out[out_n].x_off = (s32)lround(pen + pos[i].x_offset / 64.0 * sc);
            g.top = (s16)(g.top + (s32)lround(pos[i].y_offset / 64.0 * sc));
            out[out_n].g = g;
            out_n++;
        }
        pen += pos[i].x_advance / 64.0 * sc;
    }
    return out_n;
}

static s32 font_shape(s32 face, const u32 *cps, const u32 *clusters, s32 n, ShapedGlyph *out, s32 cap)
{
    if (face < 0 || face >= font_state.face_count || n <= 0)
    {
        return 0;
    }
    u64 hash = font_hash64((u64)face + 1);
    for (s32 i = 0; i < n; i++)
    {
        hash = font_hash64(hash ^ ((u64)cps[i] << 32 | clusters[i]));
    }
    hash |= 1ull << 63; // (0 is an empty slot)
    if (!font_state.runs)
    {
        font_state.runs = arena_push_array(font_state.arena, RunSlot, RUN_SLOTS);
    }
    RunSlot *slot = &font_state.runs[hash % RUN_SLOTS];
    u64 key_size = (u64)n * sizeof *cps;
    if (slot->hash == hash && slot->face == face && slot->count == n && slot->glyph_count <= cap &&
        !memcmp(slot->cps, cps, key_size) && !memcmp(slot->clusters, clusters, key_size))
    {
        memcpy(out, slot->glyphs, (u64)slot->glyph_count * sizeof *out);
        return slot->glyph_count;
    }
    s32 glyph_count = font_shape_uncached(face, cps, clusters, n, out, cap);
    u64 glyphs_size = (u64)glyph_count * sizeof *out;
    if (font_state.run_bytes + 2 * key_size + glyphs_size > RUN_BYTES_MAX)
    {
        font_runs_forget();
    }
    if (!font_state.run_arena)
    {
        font_state.run_arena = arena_create(256 * 1024);
    }
    font_state.run_bytes += 2 * key_size + glyphs_size;
    *slot = (RunSlot){.hash = hash, .face = face, .count = n, .glyph_count = glyph_count};
    slot->cps = arena_push(font_state.run_arena, key_size);
    slot->clusters = arena_push(font_state.run_arena, key_size);
    slot->glyphs = arena_push(font_state.run_arena, glyphs_size);
    memcpy(slot->cps, cps, key_size);
    memcpy(slot->clusters, clusters, key_size);
    memcpy(slot->glyphs, out, glyphs_size);
    return glyph_count;
}

// the OpenType features every run is shaped with, from a list like "-calt,ss01,liga=0" (HarfBuzz's spelling, which
// is Ghostty's); a word HarfBuzz can't read is skipped
static void font_set_features(const char *list)
{
    font_state.feature_count = 0;
    font_runs_forget(); // (shaped with the old ones)
    char copy[256];
    copy_text(copy, sizeof copy, list);
    char *save = NULL;
    for (char *word = strtok_r(copy, ", ", &save);
         word && font_state.feature_count < (s32)array_count(font_state.features); word = strtok_r(NULL, ", ", &save))
    {
        if (hb_feature_from_string(word, -1, &font_state.features[font_state.feature_count]))
        {
            font_state.feature_count++;
        }
    }
}

// ---------------------------------------------------------------------------
// sprites: drawn to fit the cell exactly

typedef struct
{
    u8 *p;
    s32 w, h;
} Canvas;

static void font_rect(Canvas *c, s32 x0, s32 y0, s32 x1, s32 y1, u8 v)
{
    x0 = MAX(x0, 0), y0 = MAX(y0, 0), x1 = MIN(x1, c->w), y1 = MIN(y1, c->h);
    for (s32 y = y0; y < y1; y++)
    {
        for (s32 x = x0; x < x1; x++)
        {
            if (c->p[y * c->w + x] < v)
            {
                c->p[y * c->w + x] = v;
            }
        }
    }
}

// anti-aliased shapes: coverage of an inside() test, sampled 4x4 per pixel
typedef bool (*Inside)(f64 x, f64 y, const void *ctx);
static void font_shape_text(Canvas *c, Inside in, const void *ctx)
{
    for (s32 y = 0; y < c->h; y++)
    {
        for (s32 x = 0; x < c->w; x++)
        {
            s32 n = 0;
            for (s32 sy = 0; sy < 4; sy++)
            {
                for (s32 sx = 0; sx < 4; sx++)
                {
                    n += in(x + (sx + 0.5) / 4, y + (sy + 0.5) / 4, ctx);
                }
            }
            u8 v = (u8)(n * 255 / 16);
            if (c->p[y * c->w + x] < v)
            {
                c->p[y * c->w + x] = v;
            }
        }
    }
}

typedef struct
{
    f64 w, h, t;
    s32 kind;
} ShapeContext;

static bool font_in_arc(f64 x, f64 y, const void *v)
{ // ╭ ╮ ╯ ╰: a quarter circle through the center
    const ShapeContext *s = v;
    f64 cx = floor((s->w - s->t) / 2) + s->t / 2; // (the center of a light line, as draw_box puts it)
    f64 cy = floor((s->h - s->t) / 2) + s->t / 2;
    f64 r = fmin(s->w - cx, cx);
    r = fmin(r, fmin(s->h - cy, cy));
    s32 k = s->kind;                               // 0 ╭ (down, right) 1 ╮ (down, left) 2 ╯ (up, left) 3 ╰ (up, right)
    f64 ox = (k == 0 || k == 3) ? cx + r : cx - r; // the circle's center
    f64 oy = (k == 0 || k == 1) ? cy + r : cy - r;
    bool right = k == 0 || k == 3, down = k == 0 || k == 1;
    // the straight parts beyond the curve
    if (down && y >= oy && fabs(x - cx) <= s->t / 2)
    {
        return true;
    }
    if (!down && y <= oy && fabs(x - cx) <= s->t / 2)
    {
        return true;
    }
    if (right && x >= ox && fabs(y - cy) <= s->t / 2)
    {
        return true;
    }
    if (!right && x <= ox && fabs(y - cy) <= s->t / 2)
    {
        return true;
    }
    // the curve, in its quadrant
    bool quad = (right ? x <= ox : x >= ox) && (down ? y <= oy : y >= oy);
    if (!quad)
    {
        return false;
    }
    f64 d = hypot(x - ox, y - oy);
    return fabs(d - r) <= s->t / 2;
}

static bool font_in_diagonal(f64 x, f64 y, const void *v)
{ // ╱ ╲ ╳
    const ShapeContext *s = v;
    f64 len = hypot(s->w, s->h), t = s->t / 2 * len;       // distance to the diagonal, scaled by its length
    bool a = fabs(x * s->h + y * s->w - s->w * s->h) <= t; // ╱
    bool b = fabs(x * s->h - y * s->w) <= t;               // ╲
    return s->kind == 0 ? a : s->kind == 1 ? b : (a || b);
}

static bool font_in_powerline(f64 x, f64 y, const void *v)
{
    const ShapeContext *s = v;
    f64 w = s->w, h = s->h, mid = h / 2;
    switch (s->kind)
    {
        case 0xE0B0:
            return x <= w * (1 - fabs(y - mid) / mid); // solid right triangle
        case 0xE0B2:
            return x >= w * fabs(y - mid) / mid; // solid left triangle
        case 0xE0B1:
            return fabs(x - w * (1 - fabs(y - mid) / mid)) <= s->t * 0.75; // thin right
        case 0xE0B3:
            return fabs(x - w * fabs(y - mid) / mid) <= s->t * 0.75; // thin left
        case 0xE0B4:
            return x * x / (w * w) + (y - mid) * (y - mid) / (mid * mid) <= 1; // right half circle
        case 0xE0B6:
            return (x - w) * (x - w) / (w * w) + (y - mid) * (y - mid) / (mid * mid) <= 1; // left half circle
        case 0xE0B5: {
            f64 r = mid, d = (x * x) / (w * w) + (y - mid) * (y - mid) / (r * r);
            return fabs(sqrt(d) - 1) * fmin(w, r) <= s->t * 0.75;
        }
        case 0xE0B7: {
            f64 r = mid, d = ((x - w) * (x - w)) / (w * w) + (y - mid) * (y - mid) / (r * r);
            return fabs(sqrt(d) - 1) * fmin(w, r) <= s->t * 0.75;
        }
        case 0xE0B8:
            return y >= h * x / w; // lower left triangle
        case 0xE0BA:
            return y >= h * (1 - x / w); // lower right triangle
        case 0xE0BC:
            return y <= h * (1 - x / w); // upper left triangle
        case 0xE0BE:
            return y <= h * x / w; // upper right triangle
    }
    return false;
}

// box drawing U+2500-U+257F: the weight of each arm, up/right/down/left:
// 0 none, 1 light, 2 heavy, 3 double; '-': dashed versions of the line
static const char *const box[128] = {
    "0101", "0202", "1010", "2020", "0101-3", "0202-3", "1010-3", "2020-3", "0101-4", "0202-4", "1010-4", "2020-4",
    "0110", "0210", "0120", "0220", "0011",   "0012",   "0021",   "0022",   "1100",   "1200",   "2100",   "2200",
    "1001", "1002", "2001", "2002", "1110",   "1210",   "2110",   "1120",   "2120",   "2210",   "1220",   "2220",
    "1011", "1012", "2011", "1021", "2021",   "2012",   "1022",   "2022",   "0111",   "0112",   "0211",   "0212",
    "0121", "0122", "0221", "0222", "1101",   "1102",   "1201",   "1202",   "2101",   "2102",   "2201",   "2202",
    "1111", "1112", "1211", "1212", "2111",   "1121",   "2121",   "2112",   "2211",   "1122",   "1221",   "2212",
    "1222", "2122", "2221", "2222", "0101-2", "0202-2", "1010-2", "2020-2", "0303",   "3030",   "0310",   "0130",
    "0330", "0013", "0031", "0033", "1300",   "3100",   "3300",   "1003",   "3001",   "3003",   "1310",   "3130",
    "3330", "1013", "3031", "3033", "0313",   "0131",   "0333",   "1303",   "3101",   "3303",   "1313",   "3131",
    "3333", "arc0", "arc1", "arc2", "arc3",   "diag0",  "diag1",  "diag2",  "0001",   "1000",   "0100",   "0010",
    "0002", "2000", "0200", "0020", "0201",   "1020",   "0102",   "2010",
};

static void font_draw_box(Canvas *c, const char *spec)
{
    s32 t1 = font_state.m.box_thick, t2 = t1 * 2;
    s32 w = c->w, h = c->h;
    s32 up = spec[0] - '0', right = spec[1] - '0', down = spec[2] - '0', left = spec[3] - '0';
    s32 dashes = spec[4] == '-' ? spec[5] - '0' : 0;
    if (dashes)
    { // a dashed straight line
        bool horiz = right != 0;
        s32 t = (horiz ? right : up) == 2 ? t2 : t1;
        s32 len = horiz ? w : h, gap = MAX(1, len / (dashes * 4));
        for (s32 i = 0; i < dashes; i++)
        {
            s32 a = i * len / dashes + gap / 2, b = (i + 1) * len / dashes - (gap + 1) / 2;
            if (horiz)
            {
                font_rect(c, a, (h - t) / 2, b, (h - t) / 2 + t, 255);
            }
            else
            {
                font_rect(c, (w - t) / 2, a, (w - t) / 2 + t, b, 255);
            }
        }
        return;
    }
    s32 th = MAX(right == 2 || left == 2 ? t2 : t1, 0), tv = up == 2 || down == 2 ? t2 : t1;
    bool dh = right == 3 || left == 3, dv = up == 3 || down == 3;
    s32 cx = (w - t1) / 2, cy = (h - t1) / 2; // light line's top/left edge through the center
    // horizontal arms, meeting the vertical ones in the middle
    for (s32 side = 0; side < 2; side++)
    {
        s32 v = side ? right : left;
        if (!v)
        {
            continue;
        }
        s32 x0 = side ? w / 2 - (tv + 1) / 2 : 0, x1 = side ? w : w / 2 + tv / 2 + (tv & 1);
        if (!up && !down)
        {
            x0 = side ? w / 2 : 0, x1 = side ? w : w / 2 + (w & 1);
        }
        if (up || down)
        {
            x0 = side ? cx : 0;
            x1 = side ? w : cx + t1;
        }
        if (v == 3)
        { // two lines, t1 apart
            s32 y0 = cy - t1, y1 = cy + t1;
            s32 ix0 = x0, ix1 = x1;
            if (dv && side)
            {
                ix0 = cx + 2 * t1;
            }
            if (dv && !side)
            {
                ix1 = cx - t1;
            }
            font_rect(c, x0 == ix0 && dv ? (side ? cx - t1 : 0) : x0, y0,
                      x1 == ix1 && dv ? (side ? w : cx + 2 * t1) : x1, y0 + t1, 255);
            font_rect(c, ix0, y1, ix1, y1 + t1, 255);
        }
        else
        {
            s32 t = v == 2 ? t2 : t1;
            font_rect(c, x0, (h - t) / 2, x1, (h - t) / 2 + t, 255);
        }
    }
    for (s32 side = 0; side < 2; side++)
    {
        s32 v = side ? down : up;
        if (!v)
        {
            continue;
        }
        s32 y0 = side ? cy : 0, y1 = side ? h : cy + t1;
        if (!left && !right)
        {
            y0 = side ? h / 2 : 0, y1 = side ? h : h / 2 + (h & 1);
        }
        if (v == 3)
        {
            s32 x0 = cx - t1, x1 = cx + t1;
            s32 iy0 = y0, iy1 = y1;
            if (dh && side)
            {
                iy0 = cy + 2 * t1;
            }
            if (dh && !side)
            {
                iy1 = cy - t1;
            }
            font_rect(c, x0, dh ? (side ? cy - t1 : 0) : y0, x0 + t1, dh ? (side ? h : cy + 2 * t1) : y1, 255);
            font_rect(c, x1, iy0, x1 + t1, iy1, 255);
        }
        else
        {
            s32 t = v == 2 ? t2 : t1;
            s32 yy0 = y0, yy1 = y1;
            if (left || right)
            { // reach across the horizontal arm
                if (side)
                {
                    yy0 = MIN(yy0, (h - th) / 2);
                }
                else
                {
                    yy1 = MAX(yy1, (h - th) / 2 + th);
                }
            }
            font_rect(c, (w - t) / 2, yy0, (w - t) / 2 + t, yy1, 255);
        }
    }
}

static void font_draw_block(Canvas *c, u32 cp)
{
    s32 w = c->w, h = c->h;
    if (cp == 0x2580)
    {
        font_rect(c, 0, 0, w, h / 2, 255);
    }
    else if (cp >= 0x2581 && cp <= 0x2588)
    {
        font_rect(c, 0, h - (s32)lround(h * (cp - 0x2580) / 8.0), w, h, 255);
    }
    else if (cp >= 0x2589 && cp <= 0x258F)
    {
        font_rect(c, 0, 0, (s32)lround(w * (0x2590 - cp) / 8.0), h, 255);
    }
    else if (cp == 0x2590)
    {
        font_rect(c, w / 2, 0, w, h, 255);
    }
    else if (cp >= 0x2591 && cp <= 0x2593)
    {
        font_rect(c, 0, 0, w, h, (u8)(64 * (cp - 0x2590)));
    }
    else if (cp == 0x2594)
    {
        font_rect(c, 0, 0, w, (s32)lround(h / 8.0), 255);
    }
    else if (cp == 0x2595)
    {
        font_rect(c, w - (s32)lround(w / 8.0), 0, w, h, 255);
    }
    else if (cp >= 0x2596)
    { // quadrants: upper left, upper right, lower left, lower right
        static const u8 q[10] = {4, 8, 1, 1 | 4 | 8, 1 | 8, 1 | 2 | 4, 1 | 2 | 8, 2, 2 | 4, 2 | 4 | 8};
        u8 m = q[cp - 0x2596];
        if (m & 1)
        {
            font_rect(c, 0, 0, w / 2, h / 2, 255);
        }
        if (m & 2)
        {
            font_rect(c, w / 2, 0, w, h / 2, 255);
        }
        if (m & 4)
        {
            font_rect(c, 0, h / 2, w / 2, h, 255);
        }
        if (m & 8)
        {
            font_rect(c, w / 2, h / 2, w, h, 255);
        }
    }
}

static Glyph font_canvas_glyph(Canvas *c)
{
    Glyph g = {.atlas = ATLAS_GRAY, .left = 0, .top = (s16)c->h};
    if (!font_atlas_put(&font_state.atlas[ATLAS_GRAY], c->p, c->w, c->h, c->w, &g))
    {
        g.w = 0;
    }
    return g;
}

static bool font_sprite(u32 cp, s32 cells, Glyph *g)
{
    if (!font_is_sprite(cp))
    {
        return false;
    }
    cells = cells == 2 ? 2 : 1;
    if (cp < 0xE000)
    {
        cells = 1; // (box drawing is one cell, even in a wide cell)
    }
    u64 key = KEY_SPRITE(cp, cells);
    Glyph *have = font_cache_find(key);
    if (have)
    {
        *g = *have;
        return true;
    }
    Canvas c = {.w = font_state.m.cell_w * cells, .h = font_state.m.cell_h};
    ArenaTemp scratch = scratch_begin(NULL);
    c.p = arena_push(scratch.arena, (u64)c.w * (u64)c.h);
    ShapeContext s = {.w = c.w, .h = c.h, .t = font_state.m.box_thick};
    if (cp >= 0x2500 && cp <= 0x257F)
    {
        const char *spec = box[cp - 0x2500];
        if (!strncmp(spec, "arc", 3))
        {
            s.kind = spec[3] - '0', font_shape_text(&c, font_in_arc, &s);
        }
        else if (!strncmp(spec, "diag", 4))
        {
            s.kind = spec[4] - '0', font_shape_text(&c, font_in_diagonal, &s);
        }
        else
        {
            font_draw_box(&c, spec);
        }
    }
    else if (cp >= 0x2580 && cp <= 0x259F)
    {
        font_draw_block(&c, cp);
    }
    else
    {
        s.kind = (s32)cp;
        font_shape_text(&c, font_in_powerline, &s);
    }
    *g = font_canvas_glyph(&c);
    scratch_end(scratch);
    font_cache_put(key, *g);
    return true;
}

static bool font_in_curl(f64 x, f64 y, const void *v)
{
    const ShapeContext *s = v;
    f64 amp = fmax(1, s->h / 2 - s->t / 2), period = font_state.m.cell_w;
    f64 cy = s->h / 2 + amp * sin(x / period * 2 * M_PI) * 0.9;
    return fabs(y - cy) <= s->t / 2 + 0.25;
}

static Glyph font_deco(s32 kind, s32 cells)
{
    cells = cells == 2 ? 2 : 1;
    u64 key = KEY_DECO(kind, cells);
    Glyph *have = font_cache_find(key);
    if (have)
    {
        return *have;
    }
    const Metrics *m = &font_state.m;
    Canvas c = {.w = m->cell_w * cells, .h = m->cell_h};
    ArenaTemp scratch = scratch_begin(NULL);
    c.p = arena_push(scratch.arena, (u64)c.w * (u64)c.h);
    s32 t = m->ul_thick, y = m->ul_pos;
    switch (kind)
    {
        case DECO_UNDERLINE:
            font_rect(&c, 0, y, c.w, y + t, 255);
            break;
        case DECO_UNDERLINE_DOUBLE: {
            s32 y0 = MIN(y - t, c.h - 3 * t);
            font_rect(&c, 0, y0, c.w, y0 + t, 255);
            font_rect(&c, 0, y0 + 2 * t, c.w, y0 + 3 * t, 255);
            break;
        }
        case DECO_UNDERLINE_DOTTED:
            for (s32 x = 0; x < c.w; x += 2 * t)
            {
                font_rect(&c, x, y, x + t, y + t, 255);
            }
            break;
        case DECO_UNDERLINE_DASHED:
            for (s32 x = 0; x < c.w; x += MAX(m->cell_w / 2, 1))
            {
                font_rect(&c, x, y, x + m->cell_w / 4 + 1, y + t, 255);
            }
            break;
        case DECO_UNDERLINE_CURLY: { // a wave around the underline, in a band below the text
            s32 band = MAX(3 * t, m->cell_h - y);
            band = MIN(band, m->cell_h / 4 + t);
            Canvas sub = {.w = c.w, .h = band};
            sub.p = c.p + (u64)(MIN(y, c.h - band)) * (u64)c.w;
            ShapeContext sc = {.w = sub.w, .h = sub.h, .t = t};
            font_shape_text(&sub, font_in_curl, &sc);
            break;
        }
        case DECO_STRIKETHROUGH:
            font_rect(&c, 0, m->st_pos, c.w, m->st_pos + m->st_thick, 255);
            break;
        case DECO_OVERLINE:
            font_rect(&c, 0, 0, c.w, t, 255);
            break;
        case DECO_CURSOR_BLOCK:
            font_rect(&c, 0, 0, c.w, c.h, 255);
            break;
        case DECO_CURSOR_HOLLOW: {
            s32 b = m->box_thick;
            font_rect(&c, 0, 0, c.w, b, 255);
            font_rect(&c, 0, c.h - b, c.w, c.h, 255);
            font_rect(&c, 0, 0, b, c.h, 255);
            font_rect(&c, c.w - b, 0, c.w, c.h, 255);
            break;
        }
        case DECO_CURSOR_BAR:
            font_rect(&c, 0, 0, MAX(1, m->box_thick), c.h, 255);
            break;
        case DECO_CURSOR_UNDERLINE:
            font_rect(&c, 0, c.h - MAX(t, m->box_thick) - 0, c.w, c.h, 255);
            break;
    }
    Glyph g = font_canvas_glyph(&c);
    scratch_end(scratch);
    font_cache_put(key, g);
    return g;
}
