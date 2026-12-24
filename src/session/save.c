// Saving a session: its tabs, splits and floats, each pane's directory, scrollback and program, into a directory of its
// own.

static bool save_alternate_screen(const char *sid, const char *bid)
{
    Json *r = saved_block_sync(
        sid, bid, "format",
        "{\"format\":\"vt\",\"extra_modes\":true,\"area\":{\"from\":{\"tag\":\"active\",\"x\":0,\"y\":0},"
        "\"to\":{\"tag\":\"active\",\"x\":0,\"y\":0}}}");
    const char *s = json_get_str(r, "content", "");
    bool alt = strstr(s, "\x1b[?1049h") || strstr(s, "\x1b[?1047h") || strstr(s, "\x1b[?47h");
    json_free(r);
    return alt;
}

// the pane's scrollback and screen, as text with its colours, lines unwrapped
// (they wrap again to the new pane's width); false if there's nothing to keep
static bool save_scrollback(const char *sid, const char *bid, Buffer *out)
{
    Json *r = saved_block_sync(sid, bid, "format", "{\"format\":\"vt\",\"unwrap\":true,\"max_bytes\":983040}");
    if (!r)
    {
        return false;
    }
    const Json *c = json_get(r, "content");
    if (c && c->type == J_STR)
    {
        buffer_append(out, c->s, c->slen);
    }
    s64 id = json_get_int(r, "id", -1, -1, INT64_MAX); // (Rex's blob id is a number; -1: it all came at once)
    json_free(r);
    while (id >= 0 && out->len < MAX_SCROLLBACK)
    { // (the rest, a part at a time)
        char args[128];
        snprintf(args, sizeof args, "{\"id\":%" PRId64 ",\"offset\":%" PRIu64 ",\"max_bytes\":983040}", id,
                 (u64)out->len);
        r = saved_block_sync(sid, bid, "blob_read", args);
        if (!r)
        {
            saved_incomplete = true; // (the newest lines are the ones missing)
            break;
        }
        const Json *d = json_get(r, "data");
        bool eof = json_get_bool(r, "eof", true);
        if (d && d->type == J_STR && d->slen)
        {
            buffer_append(out, d->s, d->slen);
        }
        else
        {
            eof = true;
        }
        json_free(r);
        if (eof)
        {
            break;
        }
    }
    while (out->len && isspace(out->p[out->len - 1]))
    {
        out->len--; // (the screen's empty rows)
    }
    if (!out->len)
    {
        return false; // (nothing came: no buffer either)
    }
    out->p[out->len] = 0;
    if (out->p[out->len - 1] != '\n')
    {
        buffer_append_text(out, "\r\n"); // (the old prompt: the new one goes below it)
    }
    char when[64] = "";
    time_t t = time(NULL);
    struct tm tm;
    if (localtime_r(&t, &tm))
    {
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
    }
    buffer_printf(out, "\x1b[0;2m── saved %s ──\x1b[0m\r\n", when); // (what's above came before)
    return true;
}

static const Json *save_view_block(const Json *layer, const char *bid)
{
    for (const Json *b = json_first(layer, "blocks"); b; b = b->next)
    {
        if (!strcmp(json_get_str(b, "block_id", ""), bid))
        {
            return b;
        }
    }
    return NULL;
}

// The command that starts Neovim on the session in file (its path has no '). Not nvim -S FILE: Neovim runs that as
// :source FILE, where % and # stand for other files and `...` is a command to run, and the path has the session's
// name, which any client of the server can give.
static void save_nvim_command(Buffer *command, const char *file)
{
    char source[1500];
    snprintf(source, sizeof source, "exe 'source' fnameescape('%s')", file);
    buffer_append_text(command, "nvim -c ");
    shell_quote(command, source);
}

static void save_block(SaveContext *c, const char *sid, const Json *layer, const char *bid, const char *tmp,
                       const char *final, Buffer *j)
{
    s32 n = c->pane_count++;
    const Json *vb = save_view_block(layer, bid);
    const char *label = json_get_str(vb, "label", "shell");
    f64 asked_at = time_now_ms();
    Json *p = saved_block_sync(sid, bid, "process", "{}");
    bool answers = p || (saved_time_left(1) && time_now_ms() - asked_at < SAVED_BLOCK_MS);
    const Json *child = json_get(p, "child"), *fg = json_get(p, "foreground");
    const char *cwd = json_get_str(child, "cwd", json_get_str(fg, "cwd", ""));
    s32 cpid = (s32)json_get_int(child, "pid", -1, -1, INT32_MAX),
        fpid = (s32)json_get_int(fg, "pid", -1, -1, INT32_MAX);
    const char *fname = json_get_str(fg, "name", "");
    const char *fcwd = json_get_str(fg, "cwd", cwd);
    Buffer run = {0};
    char program[64] = "";
    bool redraws = false; // (a program that draws itself again: its old screen isn't kept)
    bool start = false;   // it starts again by itself (Rex's resume, Claude, Neovim); else it's typed, for Enter
    if (fg && fpid > 0 && fpid != cpid)
    { // a program runs in it
        char file[1400];
        snprintf(program, sizeof program, "%s", fname);
        if (saved_resume_record(sid, bid, fpid, &run))
        {
            redraws = saved_is_claude(fg);
            start = true;
        }
        else if (saved_is_claude(fg))
        {
            start = true;
            snprintf(program, sizeof program, "claude");
            redraws = true;
            if (!saved_claude_command(c, fpid, fcwd, &run))
            {
                saved_add_warning(c, "couldn't tell which conversation %s had open", "Claude");
            }
        }
        else if (!strncmp(fname, "nvim", 4) &&
                 (snprintf(file, sizeof file, "%s/nvim-%d.vim", tmp, n), nvim_save_session(c, fpid, file)))
        {
            snprintf(program, sizeof program, "nvim");
            start = true;
            snprintf(file, sizeof file, "%s/nvim-%d.vim", final, n);
            save_nvim_command(&run, file);
        }
        else if (!proc_cmdline(fpid, fname, json_get_str(fg, "path", ""), &run))
        {
            saved_add_warning(c, "couldn't read %s's command line: it won't start again", fname);
        }
        if (run.len && *fcwd && strcmp(fcwd, cwd) != 0)
        { // (it ran somewhere else than its shell is)
            Buffer w = {0};
            buffer_append_text(&w, "cd ");
            shell_quote(&w, fcwd);
            buffer_append_text(&w, " && ");
            buffer_append(&w, run.p, run.len);
            buffer_free(&run);
            run = w;
        }
        if (*program && !start && run.len)
        { // (a command that could do anything again: you press Enter)
            char typed[96];
            snprintf(typed, sizeof typed, "%s typed", program);
            saved_add_program(c, typed);
        }
        else if (*program)
        {
            saved_add_program(c, program);
        }
    }
    buffer_append_text(j, "{\"block\":{");
    buffer_append_text(j, "\"cwd\":");
    json_quote_str(j, cwd);
    if (strcmp(label, "shell") != 0)
    {
        json_kv(j, "label", label);
    }
    if (*program)
    {
        json_kv(j, "program", program);
    }
    if (run.len)
    {
        json_kv(j, "run", (char *)run.p);
        buffer_append_text(j, start ? ",\"start\":true" : ",\"start\":false");
    }
    Buffer sb = {0};
    if (answers && !redraws && !save_alternate_screen(sid, bid) && save_scrollback(sid, bid, &sb))
    {
        char name[32], path[1400];
        snprintf(name, sizeof name, "b%d.vt", n);
        snprintf(path, sizeof path, "%s/%s", tmp, name);
        if (file_write(path, sb.p, sb.len))
        {
            json_kv(j, "scrollback", name);
        }
        else
        {
            c->write_failed = true;
        }
    }
    buffer_append_text(j, "}}");
    buffer_free(&sb);
    buffer_free(&run);
    json_free(p);
}

// a part of a layout with nothing to save: the help's and the tutor's panes, and second windows on a buffer (one is
// saved for each)
static bool save_layout_is_empty(const Json *layer, const Json *node, s32 depth)
{
    const Json *sp = json_get(node, "split");
    if (sp)
    {
        return depth < 64 && save_layout_is_empty(layer, json_get(sp, "before"), depth + 1) &&
               save_layout_is_empty(layer, json_get(sp, "after"), depth + 1);
    }
    const Json *block = save_view_block(layer, json_get_str(node, "block_id", ""));
    const char *label = json_get_str(block, "label", "");
    return help_block_is_unsaved(label) || view_label_buffer(label);
}

static void save_layout(SaveContext *c, const char *sid, const Json *layer, const Json *node, const char *tmp,
                        const char *final, Buffer *j, const char *focused, s32 *focus_at, s32 depth)
{
    const Json *sp = json_get(node, "split");
    if (sp && depth < 64)
    {
        const Json *before = json_get(sp, "before"), *after = json_get(sp, "after");
        if (save_layout_is_empty(layer, before, depth + 1) || save_layout_is_empty(layer, after, depth + 1))
        { // (one side only: the other was the help's)
            save_layout(c, sid, layer, save_layout_is_empty(layer, before, depth + 1) ? after : before, tmp, final, j,
                        focused, focus_at, depth + 1);
            return;
        }
        buffer_printf(j, "{\"split\":{\"direction\":\"%s\",\"ratio\":%.4f,\"before\":",
                      !strcmp(json_get_str(sp, "direction", ""), "vertical") ? "vertical" : "horizontal",
                      json_get_num(sp, "ratio", 0.5));
        save_layout(c, sid, layer, json_get(sp, "before"), tmp, final, j, focused, focus_at, depth + 1);
        buffer_append_text(j, ",\"after\":");
        save_layout(c, sid, layer, json_get(sp, "after"), tmp, final, j, focused, focus_at, depth + 1);
        buffer_append_text(j, "}}");
        return;
    }
    const char *bid = json_get_str(node, "block_id", "");
    if (!strcmp(bid, focused))
    {
        *focus_at = c->pane_count;
    }
    save_block(c, sid, layer, bid, tmp, final, j);
}

// the hidden panes, in a list of their own: their number
static s32 save_hidden(SaveContext *c, const char *sid, const char *tmp, const char *final, Buffer *j)
{
    Buffer request = {0};
    session_payload(&request, sid);
    Json *list = rex_call_sync(&app.rex, "session.list_blocks", (char *)request.p, saved_time_left(5000));
    buffer_free(&request);
    if (!list)
    {
        clear_error();
        saved_incomplete = true;
        saved_add_warning(c, "couldn't list the %s buffers: they aren't saved", "hidden");
        return 0;
    }
    s32 count = 0;
    for (const Json *b = json_first(list, "blocks"); b; b = b->next)
    {
        HiddenPane hidden;
        if (!hidden_from_block(b, &hidden) || help_block_is_unsaved(hidden.label))
        {
            continue;
        }
        buffer_append_text(j, count++ ? "," : ",\"hidden\":[");
        save_block(c, sid, list, hidden.block_id, tmp, final, j);
    }
    buffer_append_text(j, count ? "]" : "");
    json_free(list);
    return count;
}

// Saves the session as name. -1 on an error (errors.h); else msg says what was saved, and 1
// means it holds warnings too (unsaved Neovim buffers…).
static s32 save_now_in(const char *name, char *msg, u64 msglen)
{
    char dir[900], tmp[1200], final[1200], old[1200];
    if (!saved_name_is_good(name))
    {
        return -1;
    }
    if (!data_dir("sessions", dir, sizeof dir))
    {
        fail("$HOME isn't set: nowhere to save");
        return -1;
    }
    file_make_dirs(dir, 0700);
    saved_remove_unfinished(dir);
    snprintf(final, sizeof final, "%s/%s", dir, name);
    snprintf(tmp, sizeof tmp, "%s/.%s.saving-%d", dir, name, (s32)getpid());
    snprintf(old, sizeof old, "%s/.%s.old-%d", dir, name, (s32)getpid());
    file_remove_dir(tmp);
    if (mkdir(tmp, 0700))
    {
        fail("can't write in %s: %s", dir, strerror(errno));
        return -1;
    }
    Buffer q = {0};
    session_payload(&q, app.session_id);
    Json *view = rex_call_sync(&app.rex, "session.view", (char *)q.p, saved_time_left(10000));
    buffer_free(&q);
    if (!view)
    {
        file_remove_dir(tmp);
        return -1;
    }
    const char *sid = app.session_id;
    SaveContext c = {0};
    Buffer j = {0};
    buffer_printf(&j, "{\"version\":%d,\"name\":", SAVED_VERSION);
    json_quote_str(&j, name);
    json_kv(&j, "label", json_get_str(view, "label", app.session_label));
    buffer_printf(&j, ",\"saved_at\":%" PRId64 ",\"windows\":[", (s64)time(NULL));
    const char *active = json_get_str(view, "active_window_id", "");
    s32 wi = 0, active_at = 0;
    for (const Json *w = json_first(view, "windows"); w; w = w->next, wi++)
    {
        if (!strcmp(json_get_str(w, "window_id", ""), active))
        {
            active_at = wi;
        }
        if (wi)
        {
            buffer_append_byte(&j, ',');
        }
        buffer_append_byte(&j, '{');
        const char *wl = json_get_str(w, "label", "");
        if (*wl && strncmp(wl, "Window ", 7) != 0)
        {
            buffer_append_text(&j, "\"label\":");
            json_quote_str(&j, wl);
            buffer_append_byte(&j, ',');
        }
        const char *focused = json_get_str(w, "focused_block_id", "");
        s32 first = c.pane_count, focus_at = -1, nf = 0;
        s32 stand_ins = 0; // (a shell in place of a layout of the help or the tutor only: a pane on restore too)
        const Json *layers = json_get(w, "layers");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        { // (the tiled one comes first)
            if (!strcmp(json_get_str(l, "kind", ""), "tiled"))
            {
                buffer_append_text(&j, "\"layout\":");
                if (save_layout_is_empty(l, json_get(l, "layout"), 0))
                { // (only the tutor's pane: a shell)
                    buffer_append_text(&j, "{\"block\":{}}");
                    stand_ins = 1;
                }
                else
                {
                    save_layout(&c, sid, l, json_get(l, "layout"), tmp, final, &j, focused, &focus_at, 0);
                }
                buffer_append_byte(&j, ',');
            }
        }
        buffer_append_text(&j, "\"floats\":[");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            if (!strcmp(json_get_str(l, "kind", ""), "tiled") || save_layout_is_empty(l, json_get(l, "layout"), 0))
            {
                continue;
            }
            f64 b[4];
            float_bounds(l, b);
            if (nf++)
            {
                buffer_append_byte(&j, ',');
            }
            buffer_printf(&j, "{\"bounds\":[%.4f,%.4f,%.4f,%.4f],\"layout\":", b[0], b[1], b[2], b[3]);
            save_layout(&c, sid, l, json_get(l, "layout"), tmp, final, &j, focused, &focus_at, 0);
            buffer_append_byte(&j, '}');
        }
        buffer_printf(&j, "],\"focused\":%d}", focus_at >= 0 ? focus_at - first + stand_ins : 0);
    }
    buffer_printf(&j, "],\"active\":%d", active_at);
    s32 hidden_count = save_hidden(&c, sid, tmp, final, &j);
    buffer_append_text(&j, "}\n");
    json_free(view);
    char path[1300];
    snprintf(path, sizeof path, "%s/session.json", tmp);
    bool ok = wi > 0 && !c.write_failed && file_write(path, j.p, j.len); // (else the save before this one stays)
    buffer_free(&j);
    if (!ok)
    {
        file_remove_dir(tmp);
        if (wi)
        {
            fail("can't write in %s (is the disk full?): nothing was saved", dir);
        }
        else
        {
            fail("the session has no tabs to save");
        }
        return -1;
    }
    bool had = access(final, F_OK) == 0;
    if (had && c.nvims_waiting)
    {
        file_remove_dir(tmp);
        fail("%d Neovim%s at a prompt (-- More --, a key half typed): answer it and save again; the save there was is "
             "kept",
             c.nvims_waiting, c.nvims_waiting == 1 ? " waits" : "s wait");
        return -1;
    }
    saved_incomplete = saved_incomplete || !saved_time_left(1);
    if (had && saved_incomplete)
    {
        file_remove_dir(tmp);
        fail("some buffers didn't answer in time: the save there was is kept (another name saves what can be)");
        return -1;
    }
    if (saved_incomplete)
    {
        saved_add_warning(&c, "some %s didn't answer in time: not all of them was saved", "buffers");
    }
    file_sync_dir(tmp);
    // in place of an earlier save with this name, all at once: there is always a whole one
    bool swapped = had && !renameat2(AT_FDCWD, tmp, AT_FDCWD, final, RENAME_EXCHANGE);
    if (had && !swapped)
    { // (a file system that can't: the earlier one steps aside)
        file_remove_dir(old);
        rename(final, old);
    }
    if (!swapped && rename(tmp, final))
    {
        fail("can't save as %.900s: %s", final, strerror(errno));
        rename(old, final);
        file_remove_dir(tmp);
        return -1;
    }
    file_sync(dir);
    file_remove_dir(swapped ? tmp : old);
    char hidden[32] = "";
    if (hidden_count)
    {
        snprintf(hidden, sizeof hidden, " (%d hidden)", hidden_count);
    }
    snprintf(msg, msglen, "saved %s: %d tab%s, %d buffer%s%s%s%s%s%s", name, wi, wi == 1 ? "" : "s", c.pane_count,
             c.pane_count == 1 ? "" : "s", hidden, *c.programs ? " (" : "", c.programs, *c.programs ? ")" : "",
             *c.warn ? ". " : "");
    if (*c.warn)
    {
        u64 l = strlen(msg);
        snprintf(msg + l, msglen - l, "%s", c.warn);
    }
    return *c.warn ? 1 : 0;
}

static s32 save_now(const char *name, char *msg, u64 msglen)
{
    if (servers_refuse_remote())
    { // (scrollback and Neovim's sessions are saved as files of this machine)
        return -1;
    }
    saved_deadline = time_now_ms() + 8000;
    saved_incomplete = false;
    s32 r = save_now_in(name, msg, msglen);
    saved_deadline = 0;
    return r;
}
