// Panetypes and paneplugins, as Neovim's filetypes and ftplugins. A pane's panetype is what it shows (the help, the
// tutor) or the program running in it (nvim, lazygit, claude, bash). When the focused pane's panetype changes, its own
// keys go and rextty runs what is written for the new one: its own paneplugin (the help's keys and the tutor's), then
// <config>/paneplugin/<panetype>.lua, then the panetype autocmds. There, rextty.keymap.set(..., { pane = true }) binds
// a key of that pane only (normal_map_set_pane). Only the focused pane's keys matter, so only it is looked at.

typedef struct
{
    char block_id[96];
    char panetype[64]; // the panetype its paneplugins ran for
} PanePluginRun;

static struct
{
    PanePluginRun *runs; // (app_arena(); a pane that's gone is taken out, with its keys)
    s32 run_count, run_capacity;
    bool running;
} paneplugin_state;

// rextty's own paneplugins, as Neovim's $VIMRUNTIME/ftplugin: the keys of the help's pane and the tutor's
// (|help-keys|), which the user's paneplugin/help.lua can change
static const struct
{
    const char *panetype, *source;
} paneplugin_builtin[] = {
    {"help", "local function map(modes, lhs, rhs, desc)\n"
             "  rextty.keymap.set(modes, lhs, rhs, { pane = true, desc = desc })\n"
             "end\n"
             "map('n', '<CR>', 'help-follow')\n"
             "map('n', '<C-]>', 'help-follow')\n"
             "map('n', '<C-o>', 'help-back')\n"
             "map('n', '<C-t>', 'help-back')\n"
             "map('n', '<C-i>', 'help-forward')\n"
             "map('n', '<Tab>', 'help-forward')\n"
             "map('n', 'q', ':paneclose', 'close the help')\n"
             "map({ 'n', 'v', 'o' }, ']]', 'next-heading')\n"
             "map({ 'n', 'v', 'o' }, '[[', 'previous-heading')\n"
             "for _, key in ipairs({ 'i', 'a', 'I', 'A' }) do\n"
             "  map('n', key, function()\n"
             "    rextty.notify('the help is read in NORMAL mode (q closes it)')\n"
             "  end, 'the help is read in NORMAL mode')\n"
             "end\n"},
    {"tutor", "local function map(lhs, rhs, desc)\n"
              "  rextty.keymap.set('n', lhs, rhs, { pane = true, desc = desc })\n"
              "end\n"
              "map('<CR>', 'help-follow', 'open the help at the link')\n"
              "map('<C-]>', 'help-follow', 'open the help at the link')\n"
              "for _, key in ipairs({ 'i', 'a', 'I', 'A' }) do\n"
              "  map(key, function()\n"
              "    rextty.notify('the tutor is read in NORMAL mode: type in the shell beside it')\n"
              "  end, 'the tutor is read in NORMAL mode')\n"
              "end\n"},
};

static void panetype_of(const Pane *p, char *out, u64 size)
{
    const char *program = p ? title_get(p->block_id) : NULL;
    copy_text(out, size, !p ? "" : help_pane_is(p) ? "help" : tutor_pane_is(p) ? "tutor" : program ? program : "");
}

// rextty's paneplugin for the panetype, then the user's file, then the autocmds (errors are notified: the next runs)
static void paneplugin_run(const char *block_id, const char *panetype)
{
    for (u64 i = 0; i < array_count(paneplugin_builtin); i++)
    {
        if (!strcmp(paneplugin_builtin[i].panetype, panetype))
        {
            const char *source = paneplugin_builtin[i].source;
            if (!luaL_loadbuffer(config_lua, source, strlen(source), "=rextty's paneplugin"))
            {
                config_pcall(0, 0);
            }
            else
            {
                lua_pop(config_lua, 1); // (it's rextty's own: help_test runs it)
            }
        }
    }
    // (a program's name is the file's: one that could name a file elsewhere isn't read)
    if (!app_clean && !strchr(panetype, '/') && panetype[0] != '.')
    {
        char path[1200];
        snprintf(path, sizeof path, "%s/paneplugin/%s.lua", config_dir, panetype);
        if (access(path, R_OK) == 0)
        {
            if (luaL_loadfile(config_lua, path))
            {
                notify(true, "paneplugin/%s.lua: %s", panetype, lua_tostring(config_lua, -1));
                lua_pop(config_lua, 1);
            }
            else
            {
                config_pcall(0, 0);
            }
        }
    }
    AutocmdArgs args = {0};
    copy_text(args.pane, sizeof args.pane, block_id);
    copy_text(args.panetype, sizeof args.panetype, panetype);
    config_emit_with("panetype", &args);
}

static void paneplugin_update(void)
{
    if (!config_lua || config_in_setup || paneplugin_state.running)
    {
        return;
    }
    s32 kept = 0;
    for (s32 i = 0; i < paneplugin_state.run_count; i++)
    {
        PanePluginRun *run = &paneplugin_state.runs[i];
        if (pane_by_id(run->block_id))
        {
            paneplugin_state.runs[kept++] = *run;
        }
        else
        {
            normal_map_clear_pane(run->block_id); // (its pane is gone)
        }
    }
    paneplugin_state.run_count = kept;
    Pane *p = pane_focused();
    if (!p)
    {
        return;
    }
    char panetype[64];
    panetype_of(p, panetype, sizeof panetype);
    PanePluginRun *run = NULL;
    for (s32 i = 0; i < paneplugin_state.run_count && !run; i++)
    {
        run = !strcmp(paneplugin_state.runs[i].block_id, p->block_id) ? &paneplugin_state.runs[i] : NULL;
    }
    if (run ? !strcmp(run->panetype, panetype) : !panetype[0])
    {
        return;
    }
    if (!run)
    {
        run = arena_array_push(app_arena(), paneplugin_state.runs, paneplugin_state.run_count,
                               paneplugin_state.run_capacity);
        copy_text(run->block_id, sizeof run->block_id, p->block_id);
    }
    copy_text(run->panetype, sizeof run->panetype, panetype);
    normal_map_clear_pane(p->block_id);
    if (panetype[0])
    {
        paneplugin_state.running = true; // (what it does may change the focus: that is looked at after)
        paneplugin_run(p->block_id, panetype);
        paneplugin_state.running = false;
        app.bar_dirty = true;
    }
}

static void paneplugin_forget(void)
{
    paneplugin_state.run_count = 0;
}
