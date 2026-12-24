// Fonts for the window: fontconfig finds them, FreeType draws the glyphs (with
// Ghostty's settings: light hinting, grayscale), HarfBuzz shapes runs (so
// ligatures work), and box drawing, block elements, powerline symbols,
// underlines and the cursor are drawn here to fit the cell exactly.
//
// Glyphs go into two atlases (grayscale coverage, and premultiplied RGBA for
// color emoji) that the renderer uploads when they change.
#ifndef REXTTY_FONT_H
#define REXTTY_FONT_H

enum
{
    ATLAS_GRAY = 0,
    ATLAS_COLOR = 1
};

typedef struct
{
    u16 x, y, w, h; // where it is in its atlas (w == 0: nothing to draw)
    s16 left;       // from the cell's left edge to the glyph's left edge
    s16 top;        // from the cell's bottom up to the glyph's top edge
    u8 atlas;
} Glyph;

typedef struct
{
    u8 *data;
    s32 size, bpp;   // square, bytes per pixel (1 or 4)
    s32 x, y, row_h; // the shelf being filled
    bool dirty;      // changed since the renderer last uploaded it,
    s32 dirty_y;     // from this row on
    bool grew;       // its size changed (the texture must be made again)
} Atlas;

typedef struct
{
    s32 cell_w, cell_h;
    s32 baseline;         // from the cell's bottom up to the baseline
    s32 ul_pos, ul_thick; // underline: from the cell's top down
    s32 st_pos, st_thick; // strikethrough
    s32 box_thick;        // light box-drawing lines
} Metrics;

enum
{
    STYLE_REGULAR = 0,
    STYLE_BOLD = 1,
    STYLE_ITALIC = 2,
    STYLE_BOLD_ITALIC = 3
};

// Which face draws codepoint cp in style: FACE_SPRITE for the ones drawn here.
#define FACE_SPRITE (-1)

typedef struct
{
    s32 cell;  // the cell (index into the run's cells) the glyph belongs to
    s32 x_off; // pixels from that cell's left edge
    Glyph g;
} ShapedGlyph;

enum
{
    DECO_UNDERLINE = 1,
    DECO_UNDERLINE_DOUBLE,
    DECO_UNDERLINE_CURLY,
    DECO_UNDERLINE_DOTTED,
    DECO_UNDERLINE_DASHED,
    DECO_STRIKETHROUGH,
    DECO_OVERLINE,
    DECO_CURSOR_BLOCK,
    DECO_CURSOR_HOLLOW,
    DECO_CURSOR_BAR,
    DECO_CURSOR_UNDERLINE,
};

// family: a fontconfig family name ("" for the default). points: the size;
// scale: the display's scale (1, 2, 1.5…). 0, or -1 (and fail).
static s32 font_init(const char *family, f64 points, f64 scale);
static void font_free(void);
// the atlas has no room left, or the cache is very large (all of Unicode was shown): time to load the font again
static bool font_is_full(void);
static const Metrics *font_metrics(void);
static Atlas *font_atlas(s32 which);
static bool font_presentation_is_emoji(const u32 *cps, s32 count);
static s32 font_face_for(u32 cp, s32 style, bool emoji);
// Shape one run of text drawn with one face. cps[i] is a codepoint and
// clusters[i] the run-relative cell it came from (combining marks share their
// base's cell). Returns the number of glyphs written to out (at most cap).
static s32 font_shape(s32 face, const u32 *cps, const u32 *clusters, s32 n, ShapedGlyph *out, s32 cap);
static void font_set_features(const char *list);
// A glyph drawn here (box drawing and friends), `cells` wide.
static Glyph font_sprite(u32 cp, s32 cells);
// a line or cursor shape covering `cells` cells
static Glyph font_deco(s32 kind, s32 cells);

#endif
