// Restoring a saved session: the layout first, then each pane's scrollback and program.

// Prints the saved scrollback, then becomes the pane's shell ($2 is the name it
// runs as: "-zsh" makes it a login shell, as Rex starts it). Clearing first drops
// the echo of what's typed for the shell (it waits, unread, until the shell starts).
static const char REPLAY[] = "printf '\\033[H\\033[2J\\033[3J'; cat -- \"$1\" 2>/dev/null; printf '\\033[0m';"
                             " a0=$2; shift 2; exec -a \"$a0\" -- \"$@\"";

// (a save from before "start" was kept: Neovim's and Claude's start, the rest is typed)
static bool restore_starts_by_itself(const char *run)
{
    const char *p = run;
    bool quoted = false; // (inside '...': a " && " there is part of an argument, not where the command starts)
    for (const char *c = run; *c; c++)
    {
        quoted = *c == '\'' ? !quoted : quoted;
        if (!quoted && !strncmp(c, " && ", 4))
        {
            p = c + 4;
            break;
        }
    }
    return !strncmp(p, "nvim -S ", 8) || !strcmp(p, "claude") || !strncmp(p, "claude --resume ", 16);
}

static void restore_block(const Json *b, const char *dir, Buffer *j)
{
    const char *cwd = json_get_str(b, "cwd", ""), *label = json_get_str(b, "label", NULL);
    const char *run = json_get_str(b, "run", NULL), *sb = json_get_str(b, "scrollback", NULL);
    struct stat st;
    buffer_append_text(j, "{\"block\":{\"flavor\":\"" SHELL_FLAVOR "\"");
    if (label && *label)
    {
        json_kv(j, "label", label);
    }
    buffer_append_text(j, ",\"options\":{");
    u64 start = j->len;
    if (cwd[0] == '/' && !stat(cwd, &st) && S_ISDIR(st.st_mode))
    { // (else the shell starts at home)
        buffer_append_text(j, "\"cwd\":");
        json_quote_str(j, cwd);
    }
    if (run && *run && saved_typeable(run))
    {
        if (j->len > start)
        {
            buffer_append_byte(j, ',');
        }
        Buffer in = {0};
        buffer_append_text(&in, run);
        bool go = json_get(b, "start") ? json_get_bool(b, "start", false) : restore_starts_by_itself(run);
        if (go)
        {
            buffer_append_byte(&in, '\r'); // (Enter: it starts again; else it waits, typed, for yours)
        }
        buffer_append_text(j, "\"initial_input\":");
        json_quote_str(j, (char *)in.p);
        buffer_free(&in);
    }
    char file[1200];
    if (sb && !strchr(sb, '/'))
    {
        snprintf(file, sizeof file, "%s/%s", dir, sb);
    }
    if (sb && !strchr(sb, '/') && access(file, R_OK) == 0 && access("/bin/bash", X_OK) == 0)
    {
        char argv0[128];
        Buffer args = {0};
        shell_launch(&args, argv0, sizeof argv0);
        if (shell_kept_options(j, j->len > start))
        {
            buffer_append_byte(j, ',');
        }
        if (!strcmp(argv0, "bash"))
        { // (its startup file, rextty's, reads what a login shell does)
            buffer_append_text(j, "\"login\":false,");
        }
        buffer_append_text(j, "\"command\":[\"/bin/bash\",\"--noprofile\",\"--norc\",\"-c\",");
        json_quote_str(j, REPLAY);
        buffer_append_text(j, ",\"rextty\",");
        json_quote_str(j, file);
        buffer_append_byte(j, ',');
        json_quote_str(j, argv0);
        buffer_append(j, args.p, args.len);
        buffer_free(&args);
        buffer_append_byte(j, ']');
    }
    else
    {
        shell_options(j, j->len > start);
    }
    buffer_append_text(j, "}}}");
}

// one step of a restore; a failure is only logged (`what` it was), so that the rest of the session still comes back
static Json *restore_call(const char *method, const Buffer *request, const char *what)
{
    Json *reply = rex_call_sync(&app.rex, method, (char *)request->p, MAX(saved_time_left(5000), 1));
    if (!reply)
    {
        LOG("restore: %s: %s", what, error_message());
        clear_error();
    }
    return reply;
}

// the hidden panes, in no tab
static void restore_hidden(const Json *saved, const char *dir, const char *session_id)
{
    for (const Json *pane = json_first(saved, "hidden"); pane; pane = pane->next)
    {
        Buffer block = {0}, request = {0};
        restore_block(json_get(pane, "block"), dir, &block);
        buffer_append_text(&request, "{\"session_id\":");
        json_quote_str(&request, session_id);
        buffer_append_byte(&request, ',');
        u64 start = strlen("{\"block\":{"); // (a layout's block: session.new_block takes what is in it)
        buffer_append(&request, block.p + start, block.len - start - 1);
        Json *reply = restore_call("session.new_block", &request, "a hidden pane");
        json_free(reply);
        buffer_free(&request);
        buffer_free(&block);
    }
}

static void restore_layout(const Json *node, const char *dir, Buffer *j, s32 depth)
{
    const Json *sp = json_get(node, "split");
    if (sp && depth < 64)
    {
        f64 ratio = json_get_num(sp, "ratio", 0.5);
        if (!(ratio > 0.01 && ratio < 0.99))
        {
            ratio = 0.5;
        }
        buffer_printf(j, "{\"split\":{\"direction\":\"%s\",\"ratio\":%.4f,\"before\":",
                      !strcmp(json_get_str(sp, "direction", ""), "vertical") ? "vertical" : "horizontal", ratio);
        restore_layout(json_get(sp, "before"), dir, j, depth + 1);
        buffer_append_text(j, ",\"after\":");
        restore_layout(json_get(sp, "after"), dir, j, depth + 1);
        buffer_append_text(j, "}}");
        return;
    }
    restore_block(json_get(node, "block"), dir, j);
}

// a label no live session has: NAME, else NAME-2, NAME-3...
static void restore_free_label(const char *name, char *out, u64 n)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 ns = session_list(scratch.arena, &v);
    for (s32 k = 1; k < 1000; k++)
    {
        if (k == 1)
        {
            snprintf(out, n, "%s", name);
        }
        else
        {
            snprintf(out, n, "%s-%d", name, k);
        }
        bool taken = false;
        for (s32 i = 0; i < ns && !taken; i++)
        {
            taken = !strcmp(v[i].label, out);
        }
        if (!taken)
        {
            break;
        }
    }
    scratch_end(scratch);
}

static Json *saved_load(const char *name, char *dir, u64 dirlen)
{
    char base[900], path[1100];
    if (!saved_name_is_good(name))
    {
        return NULL;
    }
    if (!data_dir("sessions", base, sizeof base))
    {
        fail("$HOME isn't set: nowhere to look");
        return NULL;
    }
    snprintf(dir, dirlen, "%s/%s", base, name);
    snprintf(path, sizeof path, "%s/session.json", dir);
    u64 len;
    ArenaTemp scratch = scratch_begin(NULL);
    char *text = file_read(scratch.arena, path, &len);
    if (!text)
    {
        scratch_end(scratch);
        fail("no saved session %s", name);
        return NULL;
    }
    Json *s = json_parse(text, len);
    scratch_end(scratch);
    if (!s || s->type != J_OBJ || !json_get(s, "windows"))
    {
        json_free(s);
        fail("%s is damaged", path);
        return NULL;
    }
    return s;
}

static s32 saved_restore_in(const char *name, char *label, u64 labellen, char *sid_out, u64 sidlen);

static s32 saved_restore(const char *name, char *label, u64 labellen, char *sid_out, u64 sidlen)
{
    if (servers_refuse_remote())
    { // (its panes read files of this machine)
        return -1;
    }
    saved_deadline = time_now_ms() + 15000;
    s32 r = saved_restore_in(name, label, labellen, sid_out, sidlen);
    saved_deadline = 0;
    return r;
}

static s32 saved_restore_in(const char *name, char *label, u64 labellen, char *sid_out, u64 sidlen)
{
    char dir[1000];
    Json *s = saved_load(name, dir, sizeof dir);
    if (!s)
    {
        return -1;
    }
    const Json *tabs = json_get(s, "windows");
    if (!tabs || tabs->type != J_ARR || !json_len(tabs))
    {
        json_free(s);
        fail("saved session %s has no tabs", name);
        return -1;
    }
    restore_free_label(name, label, labellen);
    Buffer q = {0};
    buffer_append_text(&q, "{\"label\":");
    json_quote_str(&q, label);
    buffer_append_text(&q, ",\"initial_windows\":[");
    for (const Json *w = tabs->child; w; w = w->next)
    {
        if (w != tabs->child)
        {
            buffer_append_byte(&q, ',');
        }
        buffer_append_byte(&q, '{');
        const char *wl = json_get_str(w, "label", NULL);
        if (wl && *wl)
        {
            buffer_append_text(&q, "\"window_label\":");
            json_quote_str(&q, wl);
            buffer_append_byte(&q, ',');
        }
        buffer_append_text(&q, "\"layout\":");
        restore_layout(json_get(w, "layout"), dir, &q, 0);
        buffer_append_byte(&q, '}');
    }
    buffer_append_text(&q, "]}");
    Json *r = rex_call_sync(&app.rex, "session.create", (char *)q.p, MAX(saved_time_left(15000), 1));
    buffer_free(&q);
    if (!r)
    {
        json_free(s);
        return -1;
    }
    const char *sid = json_get_str(r, "session_id", "");
    snprintf(sid_out, sidlen, "%s", sid);
    restore_hidden(s, dir, sid);
    // floats, then each tab's focused pane (the active tab's last: focusing activates)
    const Json *made = json_get(r, "initial_windows");
    s32 nwin = json_len(tabs), active = (s32)json_get_int(s, "active", nwin - 1, 0, INT32_MAX);
    ArenaTemp scratch = scratch_begin(NULL);
    char(*focus)[96] = arena_push(scratch.arena, sizeof *focus * (u64)nwin);
    s32 wi = 0;
    const Json *mw = made ? made->child : NULL;
    for (const Json *w = tabs->child; w && mw; w = w->next, mw = mw->next, wi++)
    {
        s32 want = (s32)json_get_int(w, "focused", 0, 0, INT32_MAX), seen = 0;
        for (const Json *id = json_first(mw, "block_ids"); id; id = id->next, seen++)
        {
            if (seen == want && id->type == J_STR)
            {
                copy_text(focus[wi], sizeof focus[wi], id->s);
            }
        }
        for (const Json *f = json_first(w, "floats"); f; f = f->next)
        {
            f64 b[4];
            float_bounds(f, b);
            Buffer L = {0};
            buffer_append_text(&L, "{\"session_id\":");
            json_quote_str(&L, sid);
            json_kv(&L, "window_id", json_get_str(mw, "window_id", ""));
            buffer_printf(&L,
                          ",\"bounds\":{\"x\":%.4f,\"y\":%.4f,\"w\":%.4f,\"h\":%.4f},\"focus\":false,\"layout\":", b[0],
                          b[1], b[2], b[3]);
            restore_layout(json_get(f, "layout"), dir, &L, 0);
            buffer_append_byte(&L, '}');
            Json *lr = restore_call("session.new_layer", &L, "a float");
            buffer_free(&L);
            for (const Json *id = json_first(lr, "block_ids"); id; id = id->next, seen++)
            {
                if (seen == want && id->type == J_STR)
                {
                    copy_text(focus[wi], sizeof focus[wi], id->s);
                }
            }
            json_free(lr);
        }
    }
    for (s32 pass = 0; pass < 2; pass++)
    {
        for (s32 i = 0; i < wi; i++)
        {
            if ((i == active) != (pass == 1) || !focus[i][0])
            {
                continue;
            }
            Buffer request = {0};
            buffer_append_text(&request, "{\"session_id\":");
            json_quote_str(&request, sid);
            json_kv(&request, "block_id", focus[i]);
            buffer_append_byte(&request, '}');
            Json *focused = restore_call("session.focus_block", &request, "focus");
            json_free(focused);
            buffer_free(&request);
        }
    }
    scratch_end(scratch);
    json_free(r);
    json_free(s);
    return 0;
}
