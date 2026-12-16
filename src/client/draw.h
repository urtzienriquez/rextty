// What the rest of rextty uses from draw.c (the file says what it does).
#ifndef REXTTY_CLIENT_DRAW_H
#define REXTTY_CLIENT_DRAW_H

// The bar's glyphs, from Nerd Fonts (Ghostty has them built in; the window's default font has them): a pill's round
// ends, and the marks a tab carries (the corner shown with no bar uses them too)
#define DRAW_PILL_LEFT "\uE0B6"
#define DRAW_PILL_RIGHT "\uE0B4"
#define DRAW_PROGRESS_TINT 0.45          // how strongly a tab's progress tints it
#define DRAW_ICON_ZOOMED "\U000F0293"    // 󰊓
#define DRAW_ICON_MINIMIZED "\U000F0209" // 󰈉 (hidden: the minimize icon is a bare bar, read as a dash)
#define DRAW_ICON_MUTED "\U000F009B"     // 󰂛

// a box drawn over everything this frame (a message, the clue box): images stay out of it
typedef struct
{
    s32 x, y, w, h;
} OverlayBox;

// a pane's name: its program's title, the one rextty gave it, or its terminal's ("shell")
static const char *title_of_block(const char *block_id, char *buf, u64 n);
static const char *tab_name(const Tab *w, char *buf, u64 n);
// in the active window of the session on screen
static bool view_block_visible(const char *block_id);
static void app_title_mark_dirty(void);
// columns: one per character
// s in exactly width columns (padded, or cut with …)
static void draw_text_cell(Buffer *b, const char *s, s32 width);
// a, with t of b in it (colors given as RGB; a palette or default color: a as it is)
static u32 color_mix(u32 a, u32 b, f64 t);
// the colour the mode tints the bar with (0: none), and a part of the bar with it in it
static u32 draw_bar_tint_color(u32 status_color);
static u32 draw_tint(u32 base, u32 mode_color);
static void draw_bar(void);
static void draw_dividers(s32 z);
static bool pane_is_holding(Pane *p);
static void app_redraw_all(void);
static void draw_frame(const FloatLayer *f, s32 z);
// the panes' sizes, in the middle of each, for a while (a resize: the window's, a border's)
static void draw_sizes_show(void);
// draw them while they are wanted
static void draw_sizes(void);
static bool draw_overlay_wanted(char *text, u64 n, bool *error);

#endif
