// The screen: a grid of cells composed from the panes and the bar, written to
// the host as the difference from what it shows already.
#ifndef REXTTY_SCREEN_H
#define REXTTY_SCREEN_H

// colors: 0 is the default (the host's own theme), else a tag and a value
#define COLOR_DEFAULT 0u
#define COLOR_PALETTE(i) (0x01000000u | (u32)(i))
#define COLOR_RGB(r, g, b) (0x02000000u | (u32)(r) << 16 | (u32)(g) << 8 | (u32)(b))
#define COLOR_HEX(h) (0x02000000u | (u32)(h))

#define SCELL_SELECTED 0x8000u // in attrs: selected text (the window shows it)
#define SCELL_CURSOR 0x4000u   // and: a hollow cursor on the cell (the app window: screen_mark_cell)

typedef struct
{
    u32 fg, bg, ul;
    u16 attrs;     // GHOSTTY_STYLE_FLAG_* and the underline style
    u8 width;      // 1, 2 (a wide character), 0 (the cell after a wide one)
    u8 len;        // bytes of text; 0 is a blank
    char text[24]; // UTF-8 (a longer grapheme keeps its first codepoint)
} ScreenCell;

// a cell changed for a mark in a pane (screen_mark_line, screen_mark_cell), and what was there
typedef struct
{
    u64 pane_gen;
    s32 x, y; // in the pane
    ScreenCell *cell;
    ScreenCell under;
} ScreenMark;

typedef struct
{
    s32 cols, rows;
    Arena *arena;           // the grids, until the next resize
    ScreenCell *cur, *prev; // what to show, and what the host shows
    bool repaint;           // the host's contents are unknown: write everything
    bool no_scroll;         // the host may not scroll its rows (images on them would move too)
    // the cursor the host shows
    bool cursor_on;
    s32 cursor_x, cursor_y, cursor_shape;
    s32 cover_x, cover_y, cover_w, cover_h; // a box over the panes this frame: a pane's cursor under it isn't shown
    // the cells of the marks in the panes without the focus: in arena
    ScreenMark *marks;
    s32 mark_count, mark_capacity;
} Screen;

static void screen_resize(Screen *s, s32 cols, s32 rows);
static void screen_free(Screen *s);
// is cell x, y under the box over the panes (cover_*)?
static bool screen_covers(const Screen *s, s32 x, s32 y);
// a pane's contents into its rectangle; full redraws every row (else only
// the rows that changed). False if the pane had nothing new.
// dim: 0, or how far (0-1) to fade its colors toward its background (an unfocused pane)
// contrast: the least contrast (WCAG ratio) of its text with the background (1: any)
static bool screen_draw_pane(Screen *s, Pane *pane, bool full, f64 dim, f64 contrast);
// A pane's one mark: a row with a dashed underline across its width, or a cell as a cursor (a hollow box in the app
// window; a terminal has only its own cursor: underlined). screen_unmark puts back what was there, before the pane is
// drawn again (false: none); screen_marked: its first cell, in the pane (false: none).
static void screen_mark_line(Screen *s, const Pane *pane, s32 y, u32 color);
static void screen_mark_cell(Screen *s, const Pane *pane, s32 x, s32 y, u32 color);
static bool screen_unmark(Screen *s, const Pane *pane);
static bool screen_marked(const Screen *s, const Pane *pane, s32 *x, s32 *y);
static void screen_fill(Screen *s, s32 x, s32 y, s32 w, s32 h, u32 fg, u32 bg);
// a frame with round corners on the edge of the rectangle; what is inside stays
static void screen_frame(Screen *s, s32 x, s32 y, s32 w, s32 h, u32 fg, u32 bg);
static void screen_put(Screen *s, s32 x, s32 y, const char *glyph, u32 fg, u32 bg);
// text at x,y clipped to max columns; returns the columns used
static s32 screen_char_columns(const char *c);
static s32 screen_text_columns(const char *text);
static s32 screen_text(Screen *s, s32 x, s32 y, s32 max, const char *text, u32 fg, u32 bg, u16 attrs);
// write the difference to out (cursor: the focused pane's, or NULL to hide)
static inline void screen_flush(Screen *s, Buffer *out, Pane *cursor_pane);

#endif
