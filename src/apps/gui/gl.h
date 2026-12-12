// The OpenGL renderer, after Ghostty's (src/renderer/OpenGL.zig and its
// shaders): one pass fills the cell backgrounds from a buffer of colors, one
// draws every glyph, underline and the cursor as instanced quads from the
// glyph atlases. Text is blended in linear light with Ghostty's correction
// ("alpha-blending = linear-corrected"), into an sRGB target.
#ifndef REXTTY_GL_H
#define REXTTY_GL_H

// one glyph to draw (Ghostty's CellText)
typedef struct
{
    u16 glyph_x, glyph_y; // in its atlas
    u16 glyph_w, glyph_h;
    s16 left, top; // from the cell's left edge; from its bottom up to the glyph's top
    u16 col, row;  // the cell
    u8 color[4];   // RGBA, not premultiplied
    u8 atlas;
    u8 flags; // GLYPH_*
    u8 pad[2];
} CellText;

enum
{
    GLYPH_NO_MIN_CONTRAST = 1,
    GLYPH_IS_CURSOR = 2
};

// one image to draw (a texture from gl_image_texture), cut to a rectangle
typedef struct
{
    u32 tex;
    s32 tex_w, tex_h;
    s32 x, y, w, h;                     // where, in pixels from the grid's top-left
    f32 sx, sy, sw, sh;                 // the part of the texture, in its pixels
    s32 clip_x, clip_y, clip_w, clip_h; // what may be drawn, likewise
    bool above_text;                    // else between the cell backgrounds and the text
} GlImage;

typedef struct
{
    s32 width, height; // the drawable, in pixels
    s32 cols, rows;
    s32 cell_w, cell_h;
    s32 pad_top, pad_left; // where the grid starts
    const u32 *bg;         // cols*rows RGBA (0xAABBGGRR, little endian bytes R,G,B,A)
    u32 default_bg;        // for the padding beyond the grid... (extended from the edge cells)
    const CellText *text;
    s32 text_count;
    s32 cursor_col, cursor_row; // the block cursor, whose text takes cursor_text (-1: none)
    bool cursor_wide;
    u32 cursor_text;
    const GlImage *images; // in drawing order
    s32 image_count;
} Frame;

// with the GL context current
static s32 gl_init(void);
static void gl_free(void);
// 0 if it can't be made
static u32 gl_image_texture(const u8 *rgba, s32 w, s32 h);
static void gl_image_delete(u32 tex);
// into the framebuffer that's bound
static void gl_draw(const Frame *f);

#endif
