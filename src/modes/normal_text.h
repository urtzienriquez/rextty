// What the rest of rextty uses from normal_text.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_TEXT_H
#define REXTTY_MODES_NORMAL_TEXT_H

static bool normal_begin(void);
// copy.c: the text side of NORMAL mode (moving like Neovim, visual, yank, search)
static bool normal_active(void);
static bool normal_load_row(s32 y);
static u32 normal_codepoint_at(Point p);
static s32 normal_class(Point p, bool big);
static s32 normal_line_end(s32 y);
static s32 normal_first_char(s32 y);
static bool normal_empty_row(s32 y);
static bool normal_step_forward(Point *p);
static bool normal_back(Point *p);
static void normal_scroll_to(u64 row);
static void normal_clamp(Point *p);
static void normal_show_cursor(void);
static void normal_cursor_into_view(void);
static bool normal_block_to_end(void);
static s32 normal_row_end(s32 y);
static bool normal_make_selection(Point a, Point b, s32 mode, GhosttySelection *sel);
static void normal_update_selection(void);
// malloc'd
static char *normal_selection_text(Arena *arena, GhosttyTerminal t, const GhosttySelection *sel, u64 *len);

// a pane's text from row y at the top of its view (NORMAL's cursor at x on it)
static void normal_view_row(Pane *p, s32 top, Point cursor);
// a pane's NORMAL place, kept while another pane has the focus: let go of it (the pane's terminal goes, or it is typed
// in); where its cursor is in the pane's view (false: none there)
static void normal_place_drop(Pane *p);
static bool normal_place_in_view(const Pane *p, s32 *x, s32 *y);
// around a resize of the pane's terminal: NORMAL mode's points follow its text
static void normal_resize_begin(Pane *p);
static void normal_resize_end(Pane *p);
// that many rows of its history were put above the ones it had
static void normal_history_grew(Pane *p, s32 rows);

#endif
