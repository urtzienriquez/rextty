// Panetypes and bufferplugins, as Neovim's filetypes and ftplugins. A pane's buffertype is what it shows (the help, the
// tutor) or the program running in it (nvim, lazygit, claude, bash). When the focused pane's buffertype changes, its
// own keys go and rextty runs what is written for the new one: its own bufferplugin (the help's keys and the tutor's),
// then <config>/bufferplugin/<buffertype>.lua, then the buffertype autocmds. There, rextty.keymap.set(..., { buffer =
// true }) binds a key of that pane only (mapping_set). Only the focused pane's keys matter, so only it is
// looked at.

typedef struct
{
    char block_id[96];
    char buffertype[64]; // the buffertype its bufferplugins ran for
} PanePluginRun;

static struct
{
    PanePluginRun *runs; // (app_arena(); a pane that's gone is taken out, with its keys)
    s32 run_count, run_capacity;
    bool running;
} bufferplugin_state;

// rextty's own bufferplugins, as Neovim's $VIMRUNTIME/ftplugin: the keys of the help's pane and the tutor's
// (|help-keys|), which the user's bufferplugin/help.lua can change
static const struct
{
    const char *buffertype, *source;
} bufferplugin_builtin[] = {
    {"help", "local function map(modes, lhs, rhs, desc)\n"
             "  rextty.keymap.set(modes, lhs, rhs, { buffer = true, desc = desc })\n"
             "end\n"
             "map('n', '<CR>', '<Plug>(help-follow)')\n"
             "map('n', '<C-]>', '<Plug>(help-follow)')\n"
             "map('n', '<C-o>', '<Plug>(help-back)')\n"
             "map('n', '<C-t>', '<Plug>(help-back)')\n"
             "map('n', '<C-i>', '<Plug>(help-forward)')\n"
             "map('n', '<Tab>', '<Plug>(help-forward)')\n"
             "map('n', 'q', '<Cmd>close<CR>', 'close the help')\n"
             "map({ 'n', 'v', 'o' }, ']]', '<Plug>(next-heading)')\n"
             "map({ 'n', 'v', 'o' }, '[[', '<Plug>(previous-heading)')\n"
             "for _, key in ipairs({ 'i', 'a', 'I', 'A' }) do\n"
             "  map('n', key, function()\n"
             "    rextty.notify('the help is read in NORMAL mode (q closes it)')\n"
             "  end, 'the help is read in NORMAL mode')\n"
             "end\n"},
    {"tutor", "local function map(lhs, rhs, desc)\n"
              "  rextty.keymap.set('n', lhs, rhs, { buffer = true, desc = desc })\n"
              "end\n"
              "map('<CR>', '<Plug>(help-follow)', 'open the help at the link')\n"
              "map('<C-]>', '<Plug>(help-follow)', 'open the help at the link')\n"
              "for _, key in ipairs({ 'i', 'a', 'I', 'A' }) do\n"
              "  map(key, function()\n"
              "    rextty.notify('the tutor is read in NORMAL mode: type in the shell beside it')\n"
              "  end, 'the tutor is read in NORMAL mode')\n"
              "end\n"},
};

static void buffertype_of(const Pane *pane, char *out, u64 size)
{
    const char *program = pane ? title_get(pane->buffer_id) : NULL;
    copy_text(out, size,
              !pane                 ? ""
              : help_pane_is(pane)  ? "help"
              : tutor_pane_is(pane) ? "tutor"
              : program             ? program
                                    : "");
}

// rextty's bufferplugin for the buffertype, then the user's file, then the autocmds (errors are notified: the next
// runs)
static void bufferplugin_run(const char *block_id, const char *buffertype)
{
    for (u64 i = 0; i < array_count(bufferplugin_builtin); i++)
    {
        if (!strcmp(bufferplugin_builtin[i].buffertype, buffertype))
        {
            const char *source = bufferplugin_builtin[i].source;
            if (!luaL_loadbuffer(config_lua, source, strlen(source), "=rextty's bufferplugin"))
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
    if (!app_clean && !strchr(buffertype, '/') && buffertype[0] != '.')
    {
        char path[1200];
        snprintf(path, sizeof path, "%s/bufferplugin/%s.lua", config_dir, buffertype);
        if (access(path, R_OK) == 0)
        {
            if (luaL_loadfile(config_lua, path))
            {
                notify(true, "bufferplugin/%s.lua: %s", buffertype, lua_tostring(config_lua, -1));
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
    copy_text(args.buffertype, sizeof args.buffertype, buffertype);
    autocmd_emit_with("buffertype", &args);
}

static void bufferplugin_update(void)
{
    if (!config_lua || config_in_setup || bufferplugin_state.running)
    {
        return;
    }
    s32 kept = 0;
    for (s32 i = 0; i < bufferplugin_state.run_count; i++)
    {
        PanePluginRun *run = &bufferplugin_state.runs[i];
        if (pane_by_id(run->block_id))
        {
            bufferplugin_state.runs[kept++] = *run;
        }
        else
        {
            mapping_clear_buffer(run->block_id); // (its pane is gone)
        }
    }
    bufferplugin_state.run_count = kept;
    Pane *pane = pane_focused();
    if (!pane)
    {
        return;
    }
    char buffertype[64];
    buffertype_of(pane, buffertype, sizeof buffertype);
    PanePluginRun *run = NULL;
    for (s32 i = 0; i < bufferplugin_state.run_count && !run; i++)
    {
        run = !strcmp(bufferplugin_state.runs[i].block_id, pane->buffer_id) ? &bufferplugin_state.runs[i] : NULL;
    }
    if (run ? !strcmp(run->buffertype, buffertype) : !buffertype[0])
    {
        return;
    }
    if (!run)
    {
        run = arena_array_push(app_arena(), bufferplugin_state.runs, bufferplugin_state.run_count,
                               bufferplugin_state.run_capacity);
        copy_text(run->block_id, sizeof run->block_id, pane->buffer_id);
    }
    copy_text(run->buffertype, sizeof run->buffertype, buffertype);
    mapping_clear_buffer(pane->buffer_id);
    if (buffertype[0])
    {
        bufferplugin_state.running = true; // (what it does may change the focus: that is looked at after)
        char block_id[96];                 // (the pane can go: what runs may close the session)
        copy_text(block_id, sizeof block_id, pane->buffer_id);
        bufferplugin_run(block_id, buffertype);
        bufferplugin_state.running = false;
        app.bar_dirty = true;
    }
}

static void bufferplugin_forget(void)
{
    bufferplugin_state.run_count = 0;
}
