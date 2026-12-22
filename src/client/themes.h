// What the rest of rextty uses from themes.c (the file says what it does).
#ifndef REXTTY_CLIENT_THEMES_H
#define REXTTY_CLIENT_THEMES_H

// the colours a theme gives the panes
typedef struct
{
    GhosttyColorRgb foreground, background, cursor, selection_background;
    GhosttyColorRgb cursor_text, selection_foreground; // (when has_...: else the cell's own colours)
    bool has_cursor_text, has_selection_foreground;
    GhosttyColorRgb palette[256];
} Theme;

// a theme built in (themes_builtin.h): colours as 0xRRGGBB
typedef struct
{
    const char *name;
    u32 foreground, background, cursor, cursor_text, selection_background, selection_foreground;
    u8 has; // 1 cursor, 2 cursor_text, 4 selection_background, 8 selection_foreground
    u32 palette[16];
} ThemeBuiltin;

// xterm's 256 colours under a theme's own (the 16, the cube, the grays)
static void theme_default_palette(GhosttyColorRgb palette[256]);
// a with t of b in it
static GhosttyColorRgb theme_mix(GhosttyColorRgb a, GhosttyColorRgb b, f64 t);
static u32 theme_color(GhosttyColorRgb c);
// the theme of that name: 1, 0 if there's none, -1 on an error (fail)
static s32 theme_find(const char *name, Theme *theme);
// every theme's name, sorted (in arena)
static s32 theme_names(Arena *arena, char ***names);
// "#rrggbb"; false if it isn't that
static bool theme_parse_rgb(const char *text, GhosttyColorRgb *color);
// one colour of what is shown (rextty.color.set), by name, or palette_index >= 0 for that palette colour (name
// unused): a theme's ("#rrggbb"; a theme must be shown) or rextty's own (also a palette number or "default").
// It's shown at once, or in a theme_changed autocmd with the theme. -1 on an error (fail)
static s32 theme_color_set(const char *name, s32 palette_index, const char *value);
// a colour as rextty.color.get gives it; false: no colour of that name, or it isn't set
static bool theme_color_get(const char *name, s32 palette_index, char *text, u64 size);
// the colours' names (the palette's aside), by index; NULL past the last
static const char *theme_color_name(s32 index);
// the theme rextty.opt.theme names for the desktop's (or the host terminal's) light or dark, shown; -1 on an
// error (fail), and the colours stay as they were
static s32 theme_apply(void);
// rextty.opt.theme set and shown; -1 on an error (fail), and it stays as it was
static s32 theme_set(const char *dark, const char *light);
// the desktop (or host terminal) went dark (1), light (2) or doesn't say (0)
static void theme_set_scheme(s32 scheme);
// a pane's own terminal gets the theme's colours (what dimming and Rex's programs see)
static void theme_mirror_pane(Pane *pane);
// :themes, every theme, each shown as it's chosen; :theme NAME (none: :themes)
static s32 command_themes(Args *a);
static s32 command_theme(Args *a);

#endif
