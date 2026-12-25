// The list of saved sessions, and the commands that save, restore and delete them.

static s32 saved_count_panes(const Json *node, s32 depth, char *progs, u64 progs_size)
{
    const Json *split = json_get(node, "split");
    if (split && depth < 64)
    {
        return saved_count_panes(json_get(split, "before"), depth + 1, progs, progs_size) +
               saved_count_panes(json_get(split, "after"), depth + 1, progs, progs_size);
    }
    const char *program = json_get_str(json_get(node, "block"), "program", "");
    if (*program && !text_list_has(progs, program))
    {
        u64 length = strlen(progs);
        snprintf(progs + length, progs_size - length, "%s%s", length ? " " : "", program);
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
    DIR *folder = opendir(dir);
    if (!folder)
    {
        return 0;
    }
    s32 save_count = 0, capacity = 0;
    SavedInfo *saves = NULL;
    struct dirent *entry;
    while ((entry = readdir(folder)))
    {
        if (entry->d_name[0] == '.')
        {
            continue;
        }
        char save_dir[1000];
        Json *saved = saved_load(entry->d_name, save_dir, sizeof save_dir);
        if (!saved)
        {
            clear_error(); // (not a saved session: not listed, and nothing to report)
            continue;
        }
        SavedInfo *save = arena_array_push(arena, saves, save_count, capacity);
        copy_text(save->name, sizeof save->name, entry->d_name);
        save->at = json_get_int(saved, "saved_at", 0, 0, (s64)1 << 50);
        const Json *tabs = json_get(saved, "windows");
        s32 saved_tabs = json_len(tabs), panes = 0;
        for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
        {
            panes += saved_count_panes(json_get(w, "layout"), 0, save->programs, sizeof save->programs);
            for (const Json *f = json_first(w, "floats"); f; f = f->next)
            {
                panes += saved_count_panes(json_get(f, "layout"), 0, save->programs, sizeof save->programs);
            }
        }
        time_t t = (time_t)save->at;
        struct tm tm;
        if (localtime_r(&t, &tm))
        {
            strftime(save->when, sizeof save->when, "%Y-%m-%d %H:%M", &tm);
        }
        snprintf(save->size, sizeof save->size, "%d tab%s, %d buffer%s", saved_tabs, saved_tabs == 1 ? "" : "s", panes,
                 panes == 1 ? "" : "s");
        json_free(saved);
    }
    closedir(folder);
    for (s32 i = 1; i < save_count; i++) // (newest first)
    {
        for (s32 k = i; k > 0 && saves[k].at > saves[k - 1].at; k--)
        {
            SavedInfo t = saves[k];
            saves[k] = saves[k - 1], saves[k - 1] = t;
        }
    }
    *out = saves;
    return save_count;
}

// the live session named as the save (by label only: a session id is no save's name): its id, or false
static bool saved_open_session(const char *name, char *session_id, u64 session_id_size)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *sessions;
    s32 session_count = session_list(scratch.arena, &sessions);
    session_id[0] = 0;
    for (s32 i = 0; i < session_count; i++)
    {
        if (!strcmp(sessions[i].label, name))
        {
            copy_text(session_id, session_id_size, sessions[i].id);
            break;
        }
    }
    scratch_end(scratch);
    clear_error(); // (no answer: nothing is open, and the restore says what is wrong)
    return session_id[0] != 0;
}

static const char *saved_describe(const SavedInfo *save, char *text, u64 text_size)
{
    snprintf(text, text_size, "%s  %s%s%s%s", save->when, save->size, save->programs[0] ? "  " : "", save->programs,
             save->is_open ? "  (open)" : "");
    return text;
}

// marks the saves whose session is open
static void saved_mark_open(SavedInfo *saves, s32 save_count)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *sessions;
    s32 session_count = session_list(scratch.arena, &sessions); // (one call for the whole list)
    for (s32 i = 0; i < save_count; i++)
    {
        for (s32 j = 0; j < session_count && !saves[i].is_open; j++)
        {
            saves[i].is_open = !strcmp(sessions[j].label, saves[i].name);
        }
    }
    scratch_end(scratch);
    clear_error(); // (no answer: nothing is marked)
}

static inline s32 saved_print(void)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SavedInfo *saves;
    s32 save_count = saved_list(scratch.arena, &saves);
    if (save_count < 0)
    {
        scratch_end(scratch);
        fprintf(stderr, "rextty: $HOME isn't set\n");
        return 1;
    }
    if (!save_count)
    {
        printf("no saved sessions (save one in rextty with :sessionsave {name}, or <Space>ss)\n");
    }
    for (s32 i = 0; i < save_count; i++)
    {
        char described[300];
        saved_describe(&saves[i], described, sizeof described);
        text_drop_controls(described); // (a program's name is its own choice: it could hold escapes)
        text_drop_controls(saves[i].name);
        printf("%-24s %s\n", saves[i].name, described);
    }
    scratch_end(scratch);
    return 0;
}

static s32 saved_list_marked(Arena *arena, SavedInfo **out)
{
    s32 save_count = saved_list(arena, out);
    saved_mark_open(*out, save_count);
    return MAX(save_count, 0);
}

// ---------------------------------------------------------------------------
// The session closed before its restore. Rex holds it for :undo, its programs running, and a restore starts them again:
// two Claudes on one conversation, two Neovims on the same files. So the old one ends first, and :sessionrestore is
// what was saved, as :undo is what was closed.

#define SAVED_END_MS 5000 // (for its programs to end: Claude Code and Neovim take well under a second)

typedef struct
{
    s32 pid;
    s64 started; // (another process may get its pid)
} SavedProcess;

// what runs in a session: its shells and all they started, Neovim's own server and jobs in the background too
static SavedProcess *saved_processes(Arena *arena, const char *session_id, s32 *count)
{
    ArenaTemp scratch = scratch_begin(arena);
    SavedProcess *found = NULL;
    s32 capacity = 0, process_count = 0, process_capacity = 0;
    s32(*processes)[2] = NULL; // (each process of the machine and its parent)
    *count = 0;
    Buffer request = {.arena = scratch.arena};
    session_payload(&request, session_id);
    buffer_append_byte(&request, 0);
    Json *list = rex_call_sync(&app.rex, "session.list_blocks", (char *)request.p, saved_time_left(5000));
    for (const Json *block = json_first(list, "blocks"); block; block = block->next)
    {
        Json *process = saved_block_sync(session_id, json_get_str(block, "block_id", ""), "process", "{}");
        s32 pid = (s32)json_get_int(json_get(process, "child"), "pid", -1, -1, INT32_MAX);
        if (pid > 1)
        {
            *arena_array_push(arena, found, *count, capacity) = (SavedProcess){pid, proc_stat_field(pid, 22)};
        }
        json_free(process);
    }
    json_free(list);
    DIR *folder = opendir("/proc");
    for (struct dirent *entry; folder && (entry = readdir(folder));)
    {
        s32 pid = atoi(entry->d_name);
        if (pid > 1)
        {
            s32 *process = *arena_array_push(scratch.arena, processes, process_count, process_capacity);
            process[0] = pid, process[1] = (s32)proc_stat_field(pid, 4);
        }
    }
    if (folder)
    {
        closedir(folder);
    }
    for (s32 i = 0; i < *count; i++) // (it grows: the children of each found one, then theirs)
    {
        for (s32 j = 0; j < process_count; j++)
        {
            if (processes[j][1] == found[i].pid)
            {
                s32 pid = processes[j][0];
                *arena_array_push(arena, found, *count, capacity) = (SavedProcess){pid, proc_stat_field(pid, 22)};
            }
        }
    }
    scratch_end(scratch);
    return found;
}

// ends for good the closed session that Rex holds, the newest close: how many of its programs still run after
// SAVED_END_MS, or -1 with an error. (Rex has no call for it: it is brought back, then closed without an undo.)
static s32 saved_end_held(const char *session_id)
{
    hidden_forget_close(session_id);
    Json *back = rex_call_sync(&app.rex, "client.undo_close", "{}", 5000);
    if (!back)
    {
        prefix_error("the session closed before can't be ended: ");
        return -1;
    }
    bool is_it = !strcmp(json_get_str(back, "session_id", ""), session_id);
    json_free(back);
    if (!is_it)
    {
        fail("Rex brought back something else that was closed; nothing was restored");
        return -1;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    Buffer request = {.arena = scratch.arena};
    session_payload(&request, session_id);
    buffer_append_byte(&request, 0);
    f64 deadline_before = saved_deadline;
    saved_deadline = time_now_ms() + SAVED_END_MS; // (what runs in it is asked for)
    s32 process_count = 0, left = -1;
    Json *attached = rex_call_sync(&app.rex, "session.attach", (char *)request.p, 5000); // (to destroy it)
    SavedProcess *processes = attached ? saved_processes(scratch.arena, session_id, &process_count) : NULL;
    saved_deadline = deadline_before;
    Json *ended = attached ? rex_call_sync(&app.rex, "session.destroy", (char *)request.p, 10000) : NULL;
    if (ended)
    {
        f64 until = time_now_ms() + SAVED_END_MS;
        do
        {
            left = 0;
            for (s32 i = 0; i < process_count; i++)
            {
                left += processes[i].started >= 0 && proc_stat_field(processes[i].pid, 22) == processes[i].started;
            }
        } while (left && time_now_ms() < until && !usleep(5000));
    }
    json_free(attached);
    json_free(ended);
    scratch_end(scratch);
    return left;
}

// ---------------------------------------------------------------------------
// the commands

static s32 saved_restore_now(const char *name, const char *note)
{
    char label[160], session_id[96];
    if (saved_restore(name, label, sizeof label, session_id, sizeof session_id) || session_switch(session_id))
    {
        return -1;
    }
    notify(false, "restored %s%s%s%s", name, strcmp(label, name) ? " as " : "", strcmp(label, name) ? label : "", note);
    return 0;
}

static void saved_on_confirm_beside(void *context, s32 index, const char *text, const char *key)
{
    if (text && (text[0] == 'y' || text[0] == 'Y') && saved_restore_now(context, ""))
    {
        notify_failure("sessionrestore");
    }
}

// brings the save back and shows it; when its session is open, shows that one instead, unless `copy`
static s32 saved_restore_and_switch(const char *name, bool copy)
{
    char session_id[96];
    if (!copy && saved_open_session(name, session_id, sizeof session_id))
    {
        if (strcmp(session_id, app.session_id) && session_switch(session_id))
        {
            return -1;
        }
        notify(false, "%s is open: switched to it (:sessionrestore! %s makes a copy)", name, name);
        return 0;
    }
    HeldSession held;
    if (copy || !hidden_held_session(name, &held))
    {
        return saved_restore_now(name, "");
    }
    char dir[1000], question[400];
    Json *save = servers_refuse_remote() ? NULL : saved_load(name, dir, sizeof dir);
    bool is_good = json_len(json_get(save, "windows")) > 0;
    json_free(save);
    if (!is_good)
    { // (nothing ends for a save that can't come back: the restore says what is wrong)
        clear_error();
        return saved_restore_now(name, "");
    }
    if (held.is_newest)
    {
        s32 left = saved_end_held(held.session_id);
        if (left <= 0)
        {
            return left ? -1 : saved_restore_now(name, " (the closed one was ended)");
        }
        snprintf(question, sizeof question, "%d of %s's old programs didn't end: restore beside them? (y/n) ", left,
                 name);
    }
    else
    { // (to reach it, what was closed after it would have to come back too)
        s32 minutes = (s32)(held.left_ms / 60000) + 1;
        snprintf(question, sizeof question,
                 "%s's old programs run for up to %d more minute%s: restore beside them? (y/n) ", name, minutes,
                 minutes == 1 ? "" : "s");
    }
    prompt_open(question, NULL, true, saved_on_confirm_beside, name, strlen(name) + 1);
    return 0;
}

// Several saves brought back, and the one the cursor was on shown. One that is open stays as it is; the programs of a
// closed session that Rex still holds are ended where they can be, as for one save (saved_ask says how many can't).
static void saved_restore_several(const PickerRows *rows)
{
    char shown[96] = "", first_error[512] = "";
    s32 restored = 0, open = 0, failed = 0;
    for (s32 i = 0; i < rows->count; i++)
    {
        char label[160], session_id[96];
        const char *name = rows->ids[i];
        HeldSession held;
        clear_error();
        if (saved_open_session(name, session_id, sizeof session_id))
        {
            open++;
        }
        else
        {
            clear_error();
            if ((hidden_held_session(name, &held) && held.is_newest && saved_end_held(held.session_id) < 0) ||
                saved_restore(name, label, sizeof label, session_id, sizeof session_id))
            {
                prefix_error("%s: ", name);
                failed++ ? clear_error() : (void)take_error(first_error, sizeof first_error);
                continue;
            }
            restored++;
        }
        if (i == rows->current || !shown[0])
        {
            copy_text(shown, sizeof shown, session_id);
        }
    }
    clear_error();
    if (shown[0] && strcmp(shown, app.session_id) != 0 && session_switch(shown))
    {
        notify_failure("sessionrestore");
        return;
    }
    char already[48] = "";
    if (open)
    {
        snprintf(already, sizeof already, " (%d %s open already)", open, open == 1 ? "was" : "were");
    }
    notify(failed > 0, "restored %d session%s%s%s%s", restored, restored == 1 ? "" : "s", already,
           failed ? ", not all: " : "", first_error);
}

static s32 saved_delete_now(const char *name);

static void saved_act(void *context, const PickerRows *rows)
{
    if (!strcmp(rows->key, "<C-x>"))
    {
        picker_each(rows, saved_delete_now, "deleted", "saved session");
    }
    else if (rows->count > 1)
    {
        saved_restore_several(rows);
    }
    else if (saved_restore_and_switch(rows->ids[0], false))
    {
        notify_failure("sessionrestore");
    }
}

static bool saved_ask(void *context, const PickerRows *rows, char *question, u64 size)
{
    if (!strcmp(rows->key, "<C-x>"))
    {
        char names[240];
        picker_names(names, sizeof names, rows->ids, rows->count);
        rows->count == 1 ? snprintf(question, size, "delete the saved session %s?", names)
                         : snprintf(question, size, "delete %d saved sessions (%s)?", rows->count, names);
        return true;
    }
    s32 beside = 0;
    for (s32 i = 0; i < rows->count; i++)
    {
        HeldSession held;
        char session_id[96];
        beside += !saved_open_session(rows->ids[i], session_id, sizeof session_id) &&
                  hidden_held_session(rows->ids[i], &held) && !held.is_newest;
    }
    clear_error();
    snprintf(question, size, "the old programs of %d of them still run: restore beside them?", beside);
    return rows->count > 1 && beside; // (saved_restore_and_switch asks for one)
}

static s32 saved_save(const char *name)
{
    char msg[1024];
    s32 r = save_now(name, msg, sizeof msg);
    if (r < 0)
    {
        return -1;
    }
    notify(r > 0, "%s", msg);
    return 0;
}

static void saved_on_confirm_save(void *context, s32 index, const char *text, const char *key)
{
    if (text && (text[0] == 'y' || text[0] == 'Y') && saved_save(context))
    {
        notify_failure("sessionsave");
    }
}

static s32 command_sessionsave(Args *a)
{
    const char *name = a->rest && *a->rest ? a->rest : app.session_label;
    char dir[1000], question[300];
    Json *there = a->bang ? NULL : saved_load(name, dir, sizeof dir);
    clear_error(); // (none there)
    bool others = there && strcmp(json_get_str(there, "label", app.session_label), app.session_label);
    snprintf(question, sizeof question, "%.100s is a save of the session %.100s: replace it? (y/n) ", name,
             json_get_str(there, "label", ""));
    json_free(there);
    if (others)
    {
        prompt_open(question, NULL, true, saved_on_confirm_save, name, strlen(name) + 1);
        return 0;
    }
    return saved_save(name);
}

static s32 command_sessionrestore(Args *a)
{
    if (a->rest && *a->rest)
    {
        return saved_restore_and_switch(a->rest, a->bang);
    }
    Arena *arena = arena_create(16 * 1024);
    SavedInfo *saves;
    s32 save_count = saved_list(arena, &saves);
    if (save_count <= 0)
    {
        arena_release(arena);
        notify(false, "no saved sessions: :sessionsave {name} saves this one");
        return 0;
    }
    ArenaTemp scratch = scratch_begin(arena);
    saved_mark_open(saves, save_count);
    const char **items = arena_push_array(scratch.arena, const char *, save_count);
    for (s32 i = 0; i < save_count; i++)
    {
        Buffer row = {.arena = scratch.arena};
        picker_cell(&row, saves[i].name);
        picker_cell(&row, saves[i].is_open ? "open" : "");
        picker_cell(&row, saves[i].when);
        picker_cell(&row, saves[i].size);
        picker_cell(&row, saves[i].programs);
        buffer_append_byte(&row, 0);
        items[i] = (char *)row.p;
    }
    const char **names = arena_push_array(scratch.arena, const char *, save_count);
    for (s32 i = 0; i < save_count; i++)
    {
        names[i] = saves[i].name;
    }
    PickerOptions o = {.prompt = "saved session ",
                       .titles = "name\tstate\tsaved\tsize\tprograms",
                       .keys = {{"<CR>", "restore it"}, {"<C-x>", "delete it"}},
                       .many = "<CR> <C-x>",
                       .stays = "<C-x>",
                       .act = saved_act,
                       .asks = saved_ask,
                       .ids = names,
                       .refresh = "sessionrestore",
                       .keep_order = true,
                       .arena = arena};
    picker_open(items, save_count, &o, NULL, NULL, 0);
    scratch_end(scratch);
    return 0;
}

static s32 saved_delete_now(const char *name)
{
    char dir[900], path[1100];
    if (!saved_name_is_good(name) || !data_dir("sessions", dir, sizeof dir))
    {
        fail("%s can't be deleted", name);
        return -1;
    }
    snprintf(path, sizeof path, "%s/%s", dir, name);
    file_remove_dir(path);
    return 0;
}

static s32 saved_delete(const char *name)
{
    if (saved_delete_now(name))
    {
        return -1;
    }
    notify(false, "deleted the saved session %s", name);
    return 0;
}

static void saved_on_confirm_delete(void *context, s32 index, const char *text, const char *key)
{
    if (text && (text[0] == 'y' || text[0] == 'Y') && saved_delete(context))
    {
        notify_failure("sessiondelete");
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
        return saved_delete(a->rest);
    }
    char q[256];
    snprintf(q, sizeof q, "delete the saved session %s? (y/n) ", a->rest);
    prompt_open(q, NULL, true, saved_on_confirm_delete, a->rest, strlen(a->rest) + 1);
    return 0;
}
