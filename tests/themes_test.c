// Themes: the built-in ones, a theme init.lua sets, one in a file of the config's themes folder, and their errors.

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect(bool ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL %s: %s\n", what, error_message());
        failures++;
    }
    clear_error();
}

static bool is_rgb(GhosttyColorRgb color, u32 hex)
{
    return color.r == (u8)(hex >> 16) && color.g == (u8)(hex >> 8) && color.b == (u8)hex;
}

// the Lua global is that text (NULL: true)
static bool lua_global_is(const char *name, const char *text)
{
    lua_getglobal(config_lua, name);
    bool is = text ? lua_isstring(config_lua, -1) && !strcmp(lua_tostring(config_lua, -1), text)
                   : lua_toboolean(config_lua, -1);
    lua_pop(config_lua, 1);
    return is;
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
}

int main(void)
{
    char dir[] = "/tmp/rextty-themes-test-XXXXXX", path[256];
    if (!mkdtemp(dir))
    {
        printf("FAIL no temporary folder\n");
        return 1;
    }
    snprintf(path, sizeof path, "%s/rextty", dir), mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/rextty/themes", dir), mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/rextty/themes/mine.lua", dir);
    write_file(
        path,
        "return { foreground = '#102030', background = '#ffffff', palette = { [0] = '#000001', [255] = '#0000ff' } }");
    snprintf(path, sizeof path, "%s/rextty/themes/broken.lua", dir);
    write_file(path, "return { foreground = '#102030' }");
    snprintf(path, sizeof path, "%s/rextty/init.lua", dir);
    write_file(
        path,
        "rextty.theme.set('inline', { foreground = '#aaaaaa', background = '#111111', cursor = '#ff0000' })\n"
        "rextty.autocmd.set('theme_changed', function(args)\n"
        "  last_theme = args.theme\n"
        "  if args.theme == 'mine' then rextty.color.set('background', '#000000'); rextty.color.set(1, '#ff5555') end\n"
        "end)\n"
        "rextty.opt.theme = { dark = 'inline', light = 'mine' }\n"
        "shown_in_init = rextty.color.get('foreground')\n"
        "ok_bad = not pcall(rextty.theme.set, 'bad', { foreground = 'red', background = '#000000' })\n"
        "ok_colors_gone = not pcall(function() rextty.opt.colors = {} end)\n"
        "local t = rextty.theme.get('nord'); t.background = '#010203'; rextty.theme.set('my_nord', t)\n");
    setenv("XDG_CONFIG_HOME", dir, 1);
    options_default();
    config_setup();

    Theme theme;
    expect(theme_find("nvim_dark", &theme) == 1 && is_rgb(theme.background, 0x17191e), "nvim_dark is built in");
    expect(is_rgb(theme.palette[16], 0x000000) && is_rgb(theme.palette[231], 0xffffff), "the cube past the 16");
    expect(theme_find("no_such_theme", &theme) == 0, "an unknown name is not found");
    expect(theme_find("inline", &theme) == 1 && is_rgb(theme.cursor, 0xff0000) && is_rgb(theme.foreground, 0xaaaaaa),
           "rextty.theme.set's theme");
    expect(theme_find("mine", &theme) == 1 && is_rgb(theme.foreground, 0x102030) &&
               is_rgb(theme.palette[0], 0x000001) && is_rgb(theme.palette[255], 0x0000ff) &&
               is_rgb(theme.cursor, 0x102030),
           "a theme file (no cursor: the foreground)");
    expect(theme_find("broken", &theme) == -1 && strstr(error_message(), "needs a foreground and a background"),
           "a theme file without a background");
    expect(theme_find("../init", &theme) == 0, "a name outside the themes folder isn't looked for");
    expect(!strcmp(app.opt.theme_dark, "inline") && !strcmp(app.opt.theme_light, "mine"),
           "rextty.opt.theme {dark, light}");
    lua_getglobal(config_lua, "ok_bad");
    expect(lua_toboolean(config_lua, -1), "rextty.theme.set refuses a colour that isn't #rrggbb");
    lua_pop(config_lua, 1);

    ArenaTemp scratch = scratch_begin(NULL);
    char **names;
    s32 count = theme_names(scratch.arena, &names);
    bool has_mine = false, has_inline = false, has_builtin = false, sorted = true;
    for (s32 i = 0; i < count; i++)
    {
        has_mine = has_mine || !strcmp(names[i], "mine");
        has_inline = has_inline || !strcmp(names[i], "inline");
        has_builtin = has_builtin || !strcmp(names[i], "catppuccin_latte");
        sorted = sorted && (i == 0 || strcmp(names[i - 1], names[i]) < 0);
    }
    expect(has_mine && has_inline && has_builtin && sorted, "theme_names: every theme, sorted, once");
    scratch_end(scratch);

    app.scheme = 2;
    expect(theme_apply() == 0 && app.theme_on && is_rgb(app.theme.foreground, 0x102030), "light: the light theme");
    theme_set_scheme(1);
    expect(app.theme_on && is_rgb(app.theme.foreground, 0xaaaaaa), "dark: the dark theme, at once");
    expect(app.opt.c_tab_bg == theme_color(app.theme.background), "the tab you're on in the theme's background");

    // overrides, as Neovim's: rextty.color.set, and a theme_changed autocmd for every theme
    expect(lua_global_is("shown_in_init", "#aaaaaa"), "rextty.opt.theme in init.lua shows the theme at once");
    expect(lua_global_is("ok_colors_gone", NULL), "rextty.opt.colors is gone");
    theme_set_scheme(2);
    expect(is_rgb(app.theme.background, 0x000000) && is_rgb(app.theme.palette[1], 0xff5555) &&
               is_rgb(app.theme.foreground, 0x102030) && lua_global_is("last_theme", "mine"),
           "theme_changed: the override goes with the theme");
    theme_set_scheme(1);
    expect(is_rgb(app.theme.background, 0x111111) && lua_global_is("last_theme", "inline"), "another theme: its own");
    theme_set_scheme(2);
    expect(is_rgb(app.theme.background, 0x000000), "and back: the override again");
    expect(config_run("rextty.color.set('cursor', '#123456'); got = rextty.color.get('cursor')") == 0 &&
               is_rgb(app.theme.cursor, 0x123456) && lua_global_is("got", "#123456"),
           "rextty.color.set and get");
    expect(config_run("rextty.color.set('border_active', 4); got = rextty.color.get('border_active')") == 0 &&
               app.opt.c_border_active == COLOR_PALETTE(4) && lua_global_is("got", "4"),
           "rextty's own colours, by the same names");
    expect(config_run("got = rextty.color.list().palette[1]") == 0 && lua_global_is("got", "#ff5555"),
           "rextty.color.list");
    expect(theme_color_set("nope", -1, "#000000") == -1 && strstr(error_message(), "color: no colour 'nope'"),
           "an unknown colour");
    expect(theme_color_set("background", -1, "red") == -1 && strstr(error_message(), "\"#rrggbb\", not 'red'"),
           "a colour that isn't #rrggbb");
    expect(theme_color_set("", 256, "#000000") == -1 && strstr(error_message(), "no colour '256'"),
           "a palette number past 255");
    expect(theme_find("my_nord", &theme) == 1 && is_rgb(theme.background, 0x010203) &&
               is_rgb(theme.palette[4], 0x81a1c1),
           "rextty.theme.get, changed, and set again");
    expect(theme_set("nord", "nord") == 0 && theme_set("nrod", "nrod") == -1, "a theme there isn't");
    expect(!strcmp(app.opt.theme_dark, "nord") && !strcmp(app.opt.theme_light, "nord"), "the one before stays");
    app.opt.theme_dark[0] = app.opt.theme_light[0] = 0;
    expect(theme_apply() == 0 && !app.theme_on, "no theme");
    expect(theme_color_set("background", -1, "#000000") == -1 && strstr(error_message(), "no theme is shown"),
           "a theme's colour with no theme");
    expect(theme_color_set("bar_bg", -1, "#111111") == 0 && app.opt.c_bar_bg == COLOR_HEX(0x111111),
           "rextty's own colours with no theme");

    snprintf(path, sizeof path, "rm -rf '%s'", dir);
    if (system(path))
    {
    }
    if (!failures)
    {
        printf("themes: all passed\n");
    }
    return failures != 0;
}
