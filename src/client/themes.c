// Themes: the colours of the panes, by name, and rextty's own colours (the bar, the borders) made from them.
// rextty.opt.theme names one, or one for a dark desktop and one for a light; the desktop's switch (or the host
// terminal's, mode 2031) picks between them as it happens. A name is looked up in what init.lua gave
// rextty.theme.set, then <config>/themes/NAME.lua, then the themes built in (themes_builtin.h). No theme: in a
// terminal, the terminal's own colours; in a window, nvim_dark or nvim_light.

#include "themes_builtin.h"

static void theme_default_palette(GhosttyColorRgb palette[256])
{
    // (Tomorrow Night's 16, as Ghostty's default: a theme names its own)
    static const u32 base[16] = {0x1d1f21, 0xcc6666, 0xb5bd68, 0xf0c674, 0x81a2be, 0xb294bb, 0x8abeb7, 0xc5c8c6,
                                 0x666666, 0xd54e53, 0xb9ca4a, 0xe7c547, 0x7aa6da, 0xc397d8, 0x70c0b1, 0xeaeaea};
    for (s32 i = 0; i < 16; i++)
    {
        palette[i] = (GhosttyColorRgb){(u8)(base[i] >> 16), (u8)(base[i] >> 8), (u8)base[i]};
    }
    static const u8 level[6] = {0, 95, 135, 175, 215, 255};
    for (s32 i = 0; i < 216; i++)
    {
        palette[16 + i] = (GhosttyColorRgb){level[i / 36], level[i / 6 % 6], level[i % 6]};
    }
    for (s32 i = 0; i < 24; i++)
    {
        u8 gray = (u8)(8 + i * 10);
        palette[232 + i] = (GhosttyColorRgb){gray, gray, gray};
    }
}

static GhosttyColorRgb theme_rgb(u32 hex)
{
    return (GhosttyColorRgb){(u8)(hex >> 16), (u8)(hex >> 8), (u8)hex};
}

static GhosttyColorRgb theme_mix(GhosttyColorRgb a, GhosttyColorRgb b, f64 t)
{
    return (GhosttyColorRgb){(u8)lround(a.r + (b.r - a.r) * t), (u8)lround(a.g + (b.g - a.g) * t),
                             (u8)lround(a.b + (b.b - a.b) * t)};
}

static u32 theme_color(GhosttyColorRgb c)
{
    return COLOR_RGB(c.r, c.g, c.b);
}

static void theme_from_builtin(const ThemeBuiltin *builtin, Theme *theme)
{
    *theme = (Theme){0};
    theme_default_palette(theme->palette);
    for (s32 i = 0; i < 16; i++)
    {
        theme->palette[i] = theme_rgb(builtin->palette[i]);
    }
    theme->foreground = theme_rgb(builtin->foreground);
    theme->background = theme_rgb(builtin->background);
    theme->cursor = builtin->has & 1 ? theme_rgb(builtin->cursor) : theme->foreground;
    theme->selection_background = builtin->has & 4 ? theme_rgb(builtin->selection_background)
                                                   : theme_mix(theme->background, theme->foreground, 0.25);
    theme->has_cursor_text = builtin->has & 2;
    theme->cursor_text = theme_rgb(builtin->cursor_text);
    theme->has_selection_foreground = builtin->has & 8;
    theme->selection_foreground = theme_rgb(builtin->selection_foreground);
}

static s32 theme_find(const char *name, Theme *theme)
{
    s32 found = lua_api_theme_get(name, theme); // (init.lua's, then a file of the user's)
    if (found)
    {
        return found;
    }
    for (u64 i = 0; i < array_count(themes_builtin); i++)
    {
        if (!strcmp(themes_builtin[i].name, name))
        {
            theme_from_builtin(&themes_builtin[i], theme);
            return 1;
        }
    }
    return 0;
}

static s32 theme_compare_names(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static s32 theme_names(Arena *arena, char ***names)
{
    char **list = NULL;
    s32 count = 0, capacity = 0;
    lua_api_theme_names(arena, &list, &count, &capacity); // (init.lua's and the user's files)
    for (u64 i = 0; i < array_count(themes_builtin); i++)
    {
        *arena_array_push(arena, list, count, capacity) = (char *)themes_builtin[i].name;
    }
    qsort(list, (u64)count, sizeof *list, theme_compare_names);
    s32 kept = 0;
    for (s32 i = 0; i < count; i++)
    { // (a name given twice: once)
        if (!kept || strcmp(list[kept - 1], list[i]))
        {
            list[kept++] = list[i];
        }
    }
    *names = list;
    return kept;
}

// rextty's own colours from a theme's, as a GUI does them: the bar a shade darker than the panes, the tab you're on
// joined to them, the borders and the search in the theme's colours
static void theme_ui_colors(Options *o, const Theme *t)
{
    f64 luma = (0.2126 * t->background.r + 0.7152 * t->background.g + 0.0722 * t->background.b) / 255;
    GhosttyColorRgb black = {0, 0, 0};
    GhosttyColorRgb bar = theme_mix(t->background, black, luma < 0.5 ? 0.3 : 0.06);
    o->c_bar_bg = theme_color(bar);
    o->c_bar_fg = theme_color(theme_mix(t->foreground, t->background, 0.45));
    o->c_tab_bg = theme_color(t->background);
    o->c_tab_fg = theme_color(t->foreground);
    o->c_session = theme_color(t->foreground);
    o->c_border = theme_color(theme_mix(t->foreground, t->background, 0.8));
    o->c_border_active = theme_color(theme_mix(t->palette[4], t->background, 0.3));
    o->c_message = theme_color(t->foreground);
    o->c_mode_text = theme_color(t->foreground);
    o->c_warn = theme_color(t->palette[3]);
    o->c_error = theme_color(t->palette[1]);
    o->c_ok = theme_color(t->palette[2]);
    o->c_select = theme_color(theme_mix(bar, t->foreground, luma < 0.5 ? 0.07 : 0.12)); // (dark: a quieter lift)
    o->c_match = theme_color(t->palette[4]);
    o->c_search = theme_color(theme_mix(t->palette[3], t->background, 0.65));
    o->c_search_current = theme_color(t->palette[3]);
}

static void theme_mirror_pane(Pane *pane)
{
    if (!app.theme_on || !pane || !pane->term)
    {
        return;
    }
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &app.theme.foreground);
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &app.theme.background);
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_COLOR_CURSOR, &app.theme.cursor);
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, app.theme.palette);
}

// what is shown, to the front end, the panes' own terminals and Rex's: once after a theme, at once after a colour
static void theme_send(void)
{
    for (s32 i = 0; app.theme_on && i < app.pane_count; i++)
    {
        theme_mirror_pane(app.panes[i]);
    }
    frontend_theme_changed(app.theme_on ? &app.theme : NULL);
    if (app.theme_on)
    {
        app_theme(&app.theme.foreground, &app.theme.background, &app.theme.cursor, app.theme.palette, app.scheme);
    }
    app_redraw_all();
}

static bool theme_showing; // the theme_changed autocmds are running: a colour they set waits for theme_send

// a theme on the screen (NULL: none, the host terminal's colours) and rextty's own colours made from it; then the
// theme_changed autocmds (as Neovim's ColorScheme: what they set with rextty.color.set goes with it), and all of it
// sent once
static void theme_show(const char *name, const Theme *theme)
{
    app.theme_on = theme != NULL;
    if (theme)
    {
        app.theme = *theme;
        theme_ui_colors(&app.opt, theme);
    }
    else
    {
        options_default_colors(&app.opt);
    }
    if (!theme_showing) // (a theme_changed autocmd that sets rextty.opt.theme: shown, but no autocmds again)
    {
        theme_showing = true;
        AutocmdArgs args = {0};
        copy_text(args.theme, sizeof args.theme, name);
        autocmd_emit_with("theme_changed", &args);
        theme_showing = false;
    }
    theme_send();
}

// clang-format off
// the colours of what is shown, by the names rextty.color uses (the palette's are its numbers): the theme's ...
static const struct
{
    const char *name;
    u64 offset;
} theme_color_names[] = {
    {"foreground",           offsetof(Theme, foreground)},
    {"background",           offsetof(Theme, background)},
    {"cursor",               offsetof(Theme, cursor)},
    {"cursor_text",          offsetof(Theme, cursor_text)},
    {"selection_background", offsetof(Theme, selection_background)},
    {"selection_foreground", offsetof(Theme, selection_foreground)},
};

// ... and rextty's own
static const struct
{
    const char *name;
    u64 offset;
} theme_ui_color_names[] = {
    {"bar_bg",         offsetof(Options, c_bar_bg)},
    {"bar_fg",         offsetof(Options, c_bar_fg)},
    {"tab_bg",         offsetof(Options, c_tab_bg)},
    {"tab_fg",         offsetof(Options, c_tab_fg)},
    {"session",        offsetof(Options, c_session)},
    {"border",         offsetof(Options, c_border)},
    {"border_active",  offsetof(Options, c_border_active)},
    {"message",        offsetof(Options, c_message)},
    {"warn",           offsetof(Options, c_warn)},
    {"error",          offsetof(Options, c_error)},
    {"ok",             offsetof(Options, c_ok)},
    {"select",         offsetof(Options, c_select)},
    {"match",          offsetof(Options, c_match)},
    {"search",         offsetof(Options, c_search)},
    {"search_current", offsetof(Options, c_search_current)},
    {"mode_text",      offsetof(Options, c_mode_text)},
    {"mode_terminal",  offsetof(Options, c_mode_terminal)},
    {"mode_visual",    offsetof(Options, c_mode_visual)},
};
// clang-format on

static bool theme_parse_rgb(const char *text, GhosttyColorRgb *color)
{
    char *end = NULL;
    u64 value = text && text[0] == '#' && strlen(text) == 7 ? strtoul(text + 1, &end, 16) : 0;
    if (!end || *end)
    {
        return false;
    }
    *color = theme_rgb((u32)value);
    return true;
}

// one of rextty's own colours: "#rrggbb", a palette number (the cell's colour under the theme) or "default"
static bool theme_parse_ui_color(const char *text, u32 *color)
{
    GhosttyColorRgb rgb;
    char *end;
    if (!text)
    {
        return false;
    }
    if (!strcmp(text, "default"))
    {
        *color = COLOR_DEFAULT;
        return true;
    }
    if (theme_parse_rgb(text, &rgb))
    {
        *color = theme_color(rgb);
        return true;
    }
    s64 index = strtol(text, &end, 10);
    if (*end || end == text || index < 0 || index > 255)
    {
        return false;
    }
    *color = COLOR_PALETTE(index);
    return true;
}

// where a colour of what is shown lives, by its name (palette_index >= 0: that palette colour): a theme's
// (*rgb, and the flag that says it's set), or one of rextty's own (*ui); false if there's none of that name
static bool theme_color_at(const char *name, s32 palette_index, GhosttyColorRgb **rgb, bool **has, u32 **ui)
{
    *rgb = NULL, *has = NULL, *ui = NULL;
    if (palette_index >= 0)
    {
        *rgb = palette_index < 256 ? &app.theme.palette[palette_index] : NULL;
        return *rgb != NULL;
    }
    for (u64 i = 0; i < array_count(theme_color_names); i++)
    {
        if (!strcmp(theme_color_names[i].name, name))
        {
            *rgb = (GhosttyColorRgb *)((char *)&app.theme + theme_color_names[i].offset);
            *has = !strcmp(name, "cursor_text")            ? &app.theme.has_cursor_text
                   : !strcmp(name, "selection_foreground") ? &app.theme.has_selection_foreground
                                                           : NULL;
            return true;
        }
    }
    for (u64 i = 0; i < array_count(theme_ui_color_names); i++)
    {
        if (!strcmp(theme_ui_color_names[i].name, name))
        {
            *ui = (u32 *)((char *)&app.opt + theme_ui_color_names[i].offset);
            return true;
        }
    }
    return false;
}

static s32 theme_color_set(const char *name, s32 palette_index, const char *value)
{
    GhosttyColorRgb *rgb;
    bool *has;
    u32 *ui;
    char what[32]; // (the colour, as a message names it)
    if (palette_index >= 0)
    {
        snprintf(what, sizeof what, "%d", palette_index);
    }
    else
    {
        snprintf(what, sizeof what, "%s", name);
    }
    if (!theme_color_at(name, palette_index, &rgb, &has, &ui))
    {
        fail("color: no colour '%s' (rextty.color.list() names them; the palette's are 0 to 255)", what);
        return -1;
    }
    if (ui)
    {
        if (!theme_parse_ui_color(value, ui))
        {
            fail("color: %s: \"#rrggbb\", 0-255 or \"default\", not '%s'", what, value ? value : "nil");
            return -1;
        }
    }
    else if (!app.theme_on)
    {
        fail("color: %s: no theme is shown (rextty.opt.theme)", what);
        return -1;
    }
    else if (!theme_parse_rgb(value, rgb))
    {
        fail("color: %s: \"#rrggbb\", not '%s'", what, value ? value : "nil");
        return -1;
    }
    else if (has)
    {
        *has = true;
    }
    if (!theme_showing)
    {
        theme_send(); // (in a theme_changed autocmd: theme_show sends it all after)
    }
    return 0;
}

// a colour as rextty.color gives it ("#rrggbb", a palette number, "default"); false if there's none of that name,
// or it's a theme's and none is shown (or it isn't set: cursor_text, selection_foreground)
static bool theme_color_get(const char *name, s32 palette_index, char *text, u64 size)
{
    GhosttyColorRgb *rgb;
    bool *has;
    u32 *ui;
    if (!theme_color_at(name, palette_index, &rgb, &has, &ui))
    {
        return false;
    }
    if (ui)
    {
        u32 color = *ui;
        if ((color >> 24) == 2)
        {
            snprintf(text, size, "#%06x", color & 0xFFFFFF);
        }
        else if ((color >> 24) == 1)
        {
            snprintf(text, size, "%u", color & 0xFF);
        }
        else
        {
            snprintf(text, size, "default");
        }
        return true;
    }
    if (!app.theme_on || (has && !*has))
    {
        return false;
    }
    snprintf(text, size, "#%02x%02x%02x", rgb->r, rgb->g, rgb->b);
    return true;
}

// the names rextty.color knows, besides the palette's numbers (NULL past the last)
static const char *theme_color_name(s32 index)
{
    s32 themes = (s32)array_count(theme_color_names), uis = (s32)array_count(theme_ui_color_names);
    return index < 0              ? NULL
           : index < themes       ? theme_color_names[index].name
           : index < themes + uis ? theme_ui_color_names[index - themes].name
                                  : NULL;
}

// the name rextty.opt.theme gives for now ("": none)
static const char *theme_chosen(void)
{
    const char *name = app.scheme == 2 ? app.opt.theme_light : app.opt.theme_dark;
    if (!name[0] && frontend_draws_pixels())
    {
        name = app.scheme == 2 ? "nvim_light" : "nvim_dark"; // (a window: colours of its own)
    }
    return name;
}

static s32 theme_show_named(const char *name)
{
    if (!name[0])
    {
        theme_show("", NULL);
        return 0;
    }
    Theme theme;
    s32 found = theme_find(name, &theme);
    if (found == 0)
    {
        fail("theme: %s: no theme of that name (:themes lists them)", name);
    }
    if (found <= 0)
    {
        return -1;
    }
    theme_show(name, &theme);
    return 0;
}

static s32 theme_apply(void)
{
    if (!theme_show_named(theme_chosen()))
    {
        return 0;
    }
    if (!app.theme_on && frontend_draws_pixels())
    { // (a window with nothing shown yet: Neovim's colours, not none; the error still says what was wrong)
        theme_show_named(app.scheme == 2 ? "nvim_light" : "nvim_dark");
    }
    return -1;
}

static void theme_set_scheme(s32 scheme)
{
    if (scheme == app.scheme)
    {
        return;
    }
    const char *before = theme_chosen();
    char was[64];
    copy_text(was, sizeof was, before);
    app.scheme = scheme;
    if (strcmp(was, theme_chosen()) && theme_apply())
    {
        notify_failure(NULL);
    }
}

static s32 theme_set(const char *dark, const char *light)
{
    char was_dark[sizeof app.opt.theme_dark], was_light[sizeof app.opt.theme_light], message[512];
    copy_text(was_dark, sizeof was_dark, app.opt.theme_dark);
    copy_text(was_light, sizeof was_light, app.opt.theme_light);
    copy_text(app.opt.theme_dark, sizeof app.opt.theme_dark, dark);
    copy_text(app.opt.theme_light, sizeof app.opt.theme_light, light);
    if (!theme_apply())
    {
        return 0;
    }
    // (the ones before stay: a later light or dark switch doesn't fail again on the name)
    take_error(message, sizeof message);
    copy_text(app.opt.theme_dark, sizeof app.opt.theme_dark, was_dark);
    copy_text(app.opt.theme_light, sizeof app.opt.theme_light, was_light);
    theme_apply();
    clear_error();
    fail("%s", message);
    return -1;
}

static s32 theme_choose(const char *name)
{
    if (theme_set(name, name))
    {
        return -1;
    }
    notify(false, "theme %s (to keep it, in init.lua: rextty.opt.theme = \"%s\")", name, name);
    return 0;
}

// :themes's list: the names, in the minibuffer's arena (released after done)
typedef struct
{
    char **names;
    s32 count;
} ThemeList;

// another theme chosen in the list: shown at once, as it would look
static void theme_on_moved(void *context, s32 index)
{
    ThemeList *list = context;
    clear_error();
    if (index >= 0 && index < list->count && theme_show_named(list->names[index]))
    {
        notify_failure(NULL);
    }
}

static void theme_on_chosen(void *context, s32 index, const char *query, const char *key)
{
    ThemeList *list = context;
    clear_error();
    if (index >= 0 && index < list->count ? theme_choose(list->names[index]) : theme_apply()) // (none: as it was)
    {
        notify_failure(NULL);
    }
}

static s32 command_themes(Args *a)
{
    Arena *arena = arena_create(4096);
    ThemeList list = {0};
    list.count = theme_names(arena, &list.names);
    const char *current = theme_chosen();
    const char **rows = arena_push_array(arena, const char *, (u64)MAX(list.count, 1));
    PickerOptions options = {.prompt = "theme ",
                             .titles = "name\tset for",
                             .keep_order = true,
                             .moved = theme_on_moved,
                             .arena = arena,
                             .keys = {{"<CR>", "keep it"}}};
    for (s32 i = 0; i < list.count; i++)
    {
        bool dark = !strcmp(list.names[i], app.opt.theme_dark), light = !strcmp(list.names[i], app.opt.theme_light);
        Buffer row = {.arena = arena};
        picker_cell(&row, list.names[i]);
        picker_cell(&row, dark && light ? "dark and light" : dark ? "dark" : light ? "light" : ""); // (the option)
        buffer_append_byte(&row, 0);
        rows[i] = (char *)row.p;
        if (!strcmp(list.names[i], current))
        {
            options.selected = i;
        }
    }
    return picker_open(rows, list.count, &options, theme_on_chosen, &list, sizeof list);
}

static s32 command_theme(Args *a)
{
    const char *name = command_arg(a, 1);
    if (name)
    {
        return theme_choose(name);
    }
    const char *shown = theme_chosen(), *dark = app.opt.theme_dark, *light = app.opt.theme_light;
    if (!shown[0])
    {
        notify(false, "no theme: the terminal's own colours (:themes chooses one)");
    }
    else if (strcmp(dark, light) != 0)
    {
        notify(false, "theme %s (dark: %s, light: %s)", shown, dark[0] ? dark : "none", light[0] ? light : "none");
    }
    else
    {
        notify(false, "theme %s", shown);
    }
    return 0;
}
