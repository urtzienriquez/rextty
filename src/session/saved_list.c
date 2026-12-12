// The list of saved sessions, and the commands that save, restore and delete them.

typedef struct
{
    char name[256], desc[300];
    s64 at;
} SavedInfo;

static s32 saved_count_panes(const Json *node, s32 depth, char *progs, u64 n)
{
    const Json *sp = json_get(node, "split");
    if (sp && depth < 64)
    {
        return saved_count_panes(json_get(sp, "before"), depth + 1, progs, n) +
               saved_count_panes(json_get(sp, "after"), depth + 1, progs, n);
    }
    const char *p = json_get_str(json_get(node, "block"), "program", "");
    if (*p && !text_list_has(progs, p))
    {
        u64 l = strlen(progs);
        snprintf(progs + l, n - l, "%s%s", l ? " " : "", p);
    }
    return 1;
}

// the saved sessions, newest first, in the arena (count, or -1)
static s32 saved_list(Arena *arena, SavedInfo **out)
{
    char dir[900];
    *out = NULL;
    if (!data_dir("sessions", dir, sizeof dir))
    {
        return -1;
    }
    DIR *d = opendir(dir);
    if (!d)
    {
        return 0;
    }
    s32 n = 0, capacity = 0;
    SavedInfo *v = NULL;
    struct dirent *e;
    while ((e = readdir(d)))
    {
        if (e->d_name[0] == '.')
        {
            continue;
        }
        char d2[1000];
        Json *s = saved_load(e->d_name, d2, sizeof d2);
        if (!s)
        {
            clear_error(); // (not a saved session: not listed, and nothing to report)
            continue;
        }
        SavedInfo *x = arena_array_push(arena, v, n, capacity);
        copy_text(x->name, sizeof x->name, e->d_name);
        x->at = json_get_int(s, "saved_at", 0, 0, (s64)1 << 50);
        const Json *tabs = json_get(s, "windows");
        s32 saved_tabs = json_len(tabs), panes = 0;
        char progs[160] = "", when[64] = "";
        for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
        {
            panes += saved_count_panes(json_get(w, "layout"), 0, progs, sizeof progs);
            const Json *fl = json_get(w, "floats");
            for (const Json *f = fl ? fl->child : NULL; f; f = f->next)
            {
                panes += saved_count_panes(json_get(f, "layout"), 0, progs, sizeof progs);
            }
        }
        time_t t = (time_t)x->at;
        struct tm tm;
        if (localtime_r(&t, &tm))
        {
            strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
        }
        snprintf(x->desc, sizeof x->desc, "%s  %d tab%s, %d pane%s%s%s", when, saved_tabs, saved_tabs == 1 ? "" : "s",
                 panes, panes == 1 ? "" : "s", *progs ? "  " : "", progs);
        json_free(s);
    }
    closedir(d);
    for (s32 i = 1; i < n; i++) // (newest first)
    {
        for (s32 k = i; k > 0 && v[k].at > v[k - 1].at; k--)
        {
            SavedInfo t = v[k];
            v[k] = v[k - 1], v[k - 1] = t;
        }
    }
    *out = v;
    return n;
}

static inline s32 saved_print(void)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SavedInfo *v;
    s32 n = saved_list(scratch.arena, &v);
    if (n < 0)
    {
        scratch_end(scratch);
        fprintf(stderr, "rextty: no HOME\n");
        return 1;
    }
    if (!n)
    {
        printf("no saved sessions (save one in rextty with :sessionsave NAME, or space s s)\n");
    }
    for (s32 i = 0; i < n; i++)
    {
        text_drop_controls(v[i].desc); // (a program's name is its own choice: it could hold escapes)
        printf("%-24s %s\n", v[i].name, v[i].desc);
    }
    scratch_end(scratch);
    return 0;
}

static void saved_complete(void)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SavedInfo *v;
    s32 n = saved_list(scratch.arena, &v);
    for (s32 i = 0; i < n; i++)
    {
        picker_complete_add(v[i].name, v[i].desc);
    }
    scratch_end(scratch);
}

// ---------------------------------------------------------------------------
// the commands

static s32 saved_restore_and_switch(const char *name)
{
    char label[160], sid[96];
    if (saved_restore(name, label, sizeof label, sid, sizeof sid))
    {
        return -1;
    }
    if (session_switch(sid))
    {
        return -1;
    }
    notify(false, "restored %s%s%s", name, strcmp(label, name) ? " as " : "", strcmp(label, name) ? label : "");
    return 0;
}

static void saved_on_pick(void *context, s32 idx, const char *query, const char *key)
{
    SavedInfo *v = *(SavedInfo **)context; // (in the minibuffer's arena)
    if (idx < 0)
    {
        return;
    }
    char name[256];
    copy_text(name, sizeof name, v[idx].name);
    if (key && !strcmp(key, "ctrl-x"))
    {
        char q[300];
        snprintf(q, sizeof q, "sessiondelete %s", name);
        if (command_run(q))
        {
            notify_failure(NULL);
        }
        return;
    }
    if (saved_restore_and_switch(name))
    {
        notify_failure("sessionrestore");
    }
}

static s32 command_sessionsave(Args *a)
{
    const char *name = a->rest && *a->rest ? a->rest : app.session_label;
    char msg[1024];
    s32 r = save_now(name, msg, sizeof msg);
    if (r < 0)
    {
        return -1;
    }
    notify(r > 0, "%s", msg);
    return 0;
}

static s32 command_sessionrestore(Args *a)
{
    if (a->rest && *a->rest)
    {
        return saved_restore_and_switch(a->rest);
    }
    Arena *arena = arena_create(16 * 1024);
    SavedInfo *v;
    s32 n = saved_list(arena, &v);
    if (n <= 0)
    {
        arena_release(arena);
        notify(false, "no saved sessions: :sessionsave NAME saves this one");
        return 0;
    }
    ArenaTemp scratch = scratch_begin(arena);
    const char **items = arena_push_array(scratch.arena, const char *, 2 * n);
    for (s32 i = 0; i < n; i++)
    {
        items[i] = v[i].name, items[n + i] = v[i].desc;
    }
    PickerOptions o = {.prompt = "restore ",
                       .hint = "enter restores · ctrl-x deletes",
                       .keys = "ctrl-x",
                       .keep_order = true,
                       .arena = arena};
    picker_open_desc(items, items + n, n, &o, saved_on_pick, &v, sizeof v);
    scratch_end(scratch);
    return 0;
}

static void saved_delete_now(const char *name)
{
    char dir[900], path[1100];
    if (!saved_name_is_good(name) || !data_dir("sessions", dir, sizeof dir))
    {
        return;
    }
    snprintf(path, sizeof path, "%s/%s", dir, name);
    file_remove_dir(path);
    notify(false, "deleted the saved session %s", name);
}

static void saved_on_confirm_delete(void *context, const char *text)
{
    if (text && (text[0] == 'y' || text[0] == 'Y'))
    {
        saved_delete_now(context);
    }
}

static s32 command_sessiondelete(Args *a)
{
    char dir[1000];
    if (!a->rest || !*a->rest)
    {
        fail("sessiondelete: which one? (:sessionrestore lists them)");
        return -1;
    }
    Json *s = saved_load(a->rest, dir, sizeof dir);
    if (!s)
    {
        return -1;
    }
    json_free(s);
    if (a->bang)
    {
        saved_delete_now(a->rest);
        return 0;
    }
    char q[256];
    snprintf(q, sizeof q, "delete the saved session %s? (y/n) ", a->rest);
    prompt_open(q, NULL, true, saved_on_confirm_delete, a->rest, strlen(a->rest) + 1);
    return 0;
}
