// Images (the Kitty graphics protocol): programs send them, each pane's mirror
// keeps them, and the frontends draw them. The window draws them with OpenGL; in
// a terminal they're sent on to the host terminal.
#ifndef REXTTY_IMAGES_H
#define REXTTY_IMAGES_H

// one image to draw: which (its ID and generation), where in the pane (a cell,
// a pixel offset in it, a size in pixels), which part of it, and in what order
typedef struct PaneImage
{
    u32 id;
    u64 gen;   // changes with new pixels
    s32 layer; // GhosttyImageLayer: below the cell backgrounds, below the text, above it
    s32 z;
    s32 col, row;       // the top-left cell, in the pane's viewport (can be negative)
    u32 ox, oy;         // pixel offset within that cell
    u32 w, h;           // size drawn, in pixels
    u32 sx, sy, sw, sh; // the part of the image, in its pixels
} PaneImage;

typedef struct
{
    const u8 *px; // valid until the pane's terminal changes
    u64 len;
    u32 w, h;
    s32 format; // GhosttyKittyImageFormat: RGB, RGBA, GRAY or GRAY_ALPHA
} ImagePixels;

// a rectangle in a pane's pixels, from its top-left cell
typedef struct
{
    s64 x0, y0, x1, y1;
} ImageRect;
#define IMAGE_PIECES_MAX 32

static u64 images_serial; // changes when any pane's images do

// the PNG decoder (programs send PNGs, Neovim always does)
static void images_init(void);
// after the pane's render state update: re-read its images if they changed
static void pane_images_update(Pane *pane);
static void pane_images_free(Pane *pane);
// after output: too many images placed, and they all go
static void pane_images_limit(Pane *pane);
// output to a pane's terminal, its image commands within a budget of time
static void images_vt_write(Pane *pane, const u8 *data, u64 size);
// The parts of an image that show (at most IMAGE_PIECES_MAX): in its pane, above the row `bottom` of the screen, and
// not under a float above the pane or a box over everything (a message, a link's address).
static s32 pane_image_pieces(const Pane *pane, const PaneImage *image, s32 bottom, s32 cell_w, s32 cell_h,
                             ImageRect *pieces);
static inline bool pane_image_exists(Pane *pane, u32 id);
// 0 if it's gone
static u64 pane_image_gen(Pane *pane, u32 id);
static bool pane_image_pixels(Pane *pane, u32 id, ImagePixels *out);

#endif
