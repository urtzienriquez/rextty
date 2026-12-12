// What the rest of rextty uses from cells.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_CELLS_H
#define REXTTY_APPS_GUI_CELLS_H

// one row's glyphs, kept until the row changes
typedef struct
{
    CellText *text;
    s32 n, cap;
} Row;

static u32 gui_cells_pack(GhosttyColorRgb c, u8 a);
static void gui_cells_put_glyph(Row *r, Glyph g, s32 x, s32 y, s32 x_off, GhosttyColorRgb fg, u8 alpha, u8 flags);
static void gui_cells_build_row(s32 y, s32 cursor_x, Row *r);
static void gui_cells_reuse_moved(s32 cursor_y);

#endif
