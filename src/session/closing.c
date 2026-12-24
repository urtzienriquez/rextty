// The events before something closes (session_closing, tab_closing, window_closing, buffer_closing), which an autocmd
// can stop by failing, as in Neovim. They come from rextty's own commands, keys and lists: what a program, Rex or
// another client closes is known only after.

typedef struct
{
    char tab_id[96], buffer_id[96];
    const char *label;
    bool closes;
} ClosingWindow;

static s32 closing_buffer(const char *session_id, const char *block_id, bool force)
{
    AutocmdArgs args = {0};
    copy_text(args.session, sizeof args.session, session_id);
    copy_text(args.pane, sizeof args.pane, block_id);
    return autocmd_emit_closing("buffer_closing", &args, force);
}

static s32 closing_session(const char *session_id, const char *label, bool force)
{
    AutocmdArgs args = {0};
    copy_text(args.session, sizeof args.session, session_id);
    copy_text(args.name, sizeof args.name, label);
    return autocmd_emit_closing("session_closing", &args, force);
}

static s32 closing_windows(const Closing *closing, bool force)
{
    ArenaTemp scratch = scratch_begin(NULL);
    ClosingWindow *windows = NULL;
    s32 count = 0, capacity = 0, stay_count = 0, result = 0;
    for (const Json *w = json_first(app.view, "windows"); w; w = w->next)
    {
        const char *tab_id = json_get_str(w, "window_id", "");
        for (const Json *l = json_first(w, "layers"); l; l = l->next)
        {
            for (const Json *b = json_first(l, "blocks"); b; b = b->next)
            {
                const char *block_id = json_get_str(b, "block_id", ""), *label = view_label_of(b);
                ClosingWindow *window = arena_array_push(scratch.arena, windows, count, capacity);
                copy_text(window->tab_id, sizeof window->tab_id, tab_id);
                copy_text(window->buffer_id, sizeof window->buffer_id, view_buffer_of(block_id));
                window->label = label ? arena_copy_text(scratch.arena, label) : NULL;
                window->closes = (!closing->tab_id || !strcmp(closing->tab_id, tab_id)) &&
                                 (!closing->kept_tab_id || strcmp(closing->kept_tab_id, tab_id) != 0) &&
                                 (!closing->block_id || !strcmp(closing->block_id, block_id)) &&
                                 (!closing->stays_id || strcmp(closing->stays_id, block_id) != 0) &&
                                 (!closing->layer || closing->layer == l);
                stay_count += !window->closes;
            }
        }
    }
    for (s32 i = 0; i < count && !result; i++) // (the copies: an autocmd can change the view)
    {
        const ClosingWindow *window = &windows[i];
        if (!window->closes)
        {
            continue;
        }
        AutocmdArgs args = {0};
        copy_text(args.tab, sizeof args.tab, window->tab_id);
        copy_text(args.pane, sizeof args.pane, window->buffer_id);
        result = autocmd_emit_closing("window_closing", &args, force);
        // the buffer ends too: no other window shows it, and it isn't hidden (hidden_take_out, hidden_close_pane)
        bool ends = !app.opt.hidden || (!stay_count && (closing->block_id || !hidden_recent())) ||
                    (window->label && help_block_is_unsaved(window->label));
        for (s32 j = 0; j < count && ends; j++)
        { // (one shown in several windows that close: said once, with the last)
            ends = j == i || (windows[j].closes && j < i) || strcmp(windows[j].buffer_id, window->buffer_id) != 0;
        }
        if (!result && ends)
        {
            result = closing_buffer(app.session_id, window->buffer_id, force);
        }
    }
    scratch_end(scratch);
    return result;
}

static s32 closing_tabs(const char *tab_id, const char *kept_id, bool force)
{
    ArenaTemp scratch = scratch_begin(NULL);
    s32 count = 0, result = 0;
    ClosingWindow *tabs = arena_push_array(scratch.arena, ClosingWindow, app.tab_count); // (copies, as above)
    for (s32 i = 0; i < app.tab_count; i++)
    {
        const char *id = app.tabs[i].id;
        if ((!tab_id || !strcmp(id, tab_id)) && (!kept_id || strcmp(id, kept_id) != 0))
        {
            copy_text(tabs[count++].tab_id, sizeof tabs->tab_id, id);
        }
    }
    for (s32 i = 0; i < count && !result; i++)
    {
        AutocmdArgs args = {0};
        copy_text(args.tab, sizeof args.tab, tabs[i].tab_id);
        result = autocmd_emit_closing("tab_closing", &args, force);
    }
    scratch_end(scratch);
    return result ? result : closing_windows(&(Closing){.tab_id = tab_id, .kept_tab_id = kept_id}, force);
}
