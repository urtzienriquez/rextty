// Activity: what the programs in every terminal say they're doing (OSC 7501), and the list of panes that need you.

static const char *const state_names[] = {"idle", "done", "working", "error", "blocked"};

static s32 activity_state_of(const char *s)
{
    for (s32 i = 0; i < (s32)array_count(state_names); i++)
    {
        if (!strcmp(s, state_names[i]))
        {
            return i;
        }
    }
    return ACT_IDLE;
}

// what a blocked program waits for, in words (OSC 7501's kind; one Rex doesn't know is as if left out)
static const char *activity_blocked_words(const char *kind)
{
    static const char *const kinds[][2] = {
        {"permission", "needs permission"}, {"question", "has a question"}, {"auth", "needs a sign-in"}};
    for (u64 i = 0; i < array_count(kinds); i++)
    {
        if (!strcmp(kind, kinds[i][0]))
        {
            return kinds[i][1];
        }
    }
    return "needs you";
}

static TabMark *activity_tab_mark(const char *window_id, bool make)
{
    for (s32 i = 0; i < app.tab_mark_count; i++)
    {
        if (!strcmp(app.tab_marks[i].window_id, window_id))
        {
            return &app.tab_marks[i];
        }
    }
    if (!make || !*window_id)
    {
        return NULL;
    }
    TabMark *mark = arena_array_push(app_arena(), app.tab_marks, app.tab_mark_count, app.tab_mark_capacity);
    *mark = (TabMark){0};
    copy_text(mark->window_id, sizeof mark->window_id, window_id);
    copy_text(mark->session_id, sizeof mark->session_id, app.session_id); // (only the shown session's are marked)
    return mark;
}

static bool activity_tab_is_muted(const char *window_id)
{
    const TabMark *mark = activity_tab_mark(window_id, false);
    return mark && mark->muted;
}

static bool activity_tab_is_unread(const char *window_id)
{
    const TabMark *mark = activity_tab_mark(window_id, false);
    return mark && mark->unread;
}

static bool activity_any_muted(void)
{
    for (s32 i = 0; i < app.tab_mark_count; i++)
    {
        if (app.tab_marks[i].muted)
        {
            return true;
        }
    }
    return false;
}

// the tab a block is in, from a session's view: the window whose layers hold it ("" if none)
static const char *activity_window_in(const Json *view, const char *block_id)
{
    const Json *tabs = json_get(view, "windows");
    for (const Json *w = tabs ? tabs->child : NULL; w; w = w->next)
    {
        const Json *layers = json_get(w, "layers");
        for (const Json *l = layers ? layers->child : NULL; l; l = l->next)
        {
            const Json *blocks = json_get(l, "blocks");
            for (const Json *b = blocks ? blocks->child : NULL; b; b = b->next)
            {
                if (!strcmp(json_get_str(b, "block_id", ""), block_id))
                {
                    return json_get_str(w, "window_id", "");
                }
            }
        }
    }
    return "";
}

static Activity *activity_find(const char *block_id, bool make);

// A terminal in a muted tab: its tab looked up once, only while a tab is muted (the shown session's view has it;
// another session's is asked for, as activity_session_name asks for its name).
static bool activity_is_muted(const char *block_id)
{
    if (!activity_any_muted())
    {
        return false;
    }
    Activity *a = activity_find(block_id, false);
    if (!a)
    {
        return false;
    }
    if (!a->window_id[0])
    {
        char window_id[96];
        if (!strcmp(a->session_id, app.session_id))
        {
            copy_text(window_id, sizeof window_id, activity_window_in(app.view, block_id));
        }
        else
        {
            Buffer request = {0};
            buffer_append_text(&request, "{\"session_id\":");
            json_quote_str(&request, a->session_id);
            buffer_append_byte(&request, '}');
            Json *view = rex_call_sync(&app.rex, "session.view", (char *)request.p, 1000);
            buffer_free(&request);
            clear_error(); // (no view: not muted, as before)
            copy_text(window_id, sizeof window_id, activity_window_in(view, block_id));
            json_free(view);
        }
        if (!(a = activity_find(block_id, false))) // (events handled while waiting can grow the list)
        {
            return false;
        }
        copy_text(a->window_id, sizeof a->window_id, window_id);
    }
    return activity_tab_is_muted(a->window_id);
}

// mute the shown tab (again: unmute it): its programs still report, but nothing rings or marks it
static s32 command_tabmute(Args *a)
{
    TabMark *mark = activity_tab_mark(app.active_tab, true);
    if (!mark)
    {
        fail("tabmute: no tab");
        return -1;
    }
    mark->muted = !mark->muted;
    for (s32 i = 0; mark->muted && i < app.activity_count; i++)
    { // (what it rang already goes quiet too)
        if (!strcmp(activity_window_in(app.view, app.activities[i].block_id), app.active_tab))
        {
            app.activities[i].bell = app.activities[i].attention = false;
        }
    }
    app.bar_dirty = true;
    app_title_mark_dirty();
    notify(false, mark->muted ? "tab muted: no bells or marks from it (:tabmute again unmutes)" : "tab unmuted");
    return 0;
}

// mark the shown tab unread: • on it until it is shown again, after leaving it
static s32 command_tabunread(Args *a)
{
    TabMark *mark = activity_tab_mark(app.active_tab, true);
    if (!mark)
    {
        fail("tabunread: no tab");
        return -1;
    }
    mark->unread = true;
    mark->left = false;
    app.bar_dirty = true;
    app_title_mark_dirty();
    return 0;
}

static Activity *activity_find(const char *block_id, bool make)
{
    for (s32 i = 0; i < app.activity_count; i++)
    {
        if (!strcmp(app.activities[i].block_id, block_id))
        {
            return &app.activities[i];
        }
    }
    if (!make)
    {
        return NULL;
    }
    Activity *a = arena_array_push(app_arena(), app.activities, app.activity_count, app.activity_capacity);
    memset(a, 0, sizeof *a);
    copy_text(a->block_id, sizeof a->block_id, block_id);
    return a;
}

// what a terminal's programs say they're doing, in a word ("" when idle or unknown; muted tabs say it too)
static const char *activity_state_word(const char *block_id)
{
    const Activity *a = activity_get(block_id);
    return !a || a->state == ACT_IDLE ? "" : state_names[a->state];
}

static const Activity *activity_get(const char *block_id)
{
    return activity_find(block_id, false);
}

static void activity_fold(Activity *a)
{
    a->state = ACT_IDLE;
    for (s32 i = 0; i < a->record_count; i++)
    {
        a->state = MAX(a->state, a->rec[i].state);
    }
}

static void activity_desktop_notify(const char *title, const char *body)
{
    if (!app.opt.notify_desktop)
    {
        return;
    }
    static f64 sent_at[5]; // (the last five, oldest first: a program that sends them in a loop can't flood the desktop)
    f64 now = time_now_ms();
    if (sent_at[0] && now - sent_at[0] < 10000)
    {
        LOG("desktop notification dropped (5 in 10 s): %s", title);
        return;
    }
    memmove(sent_at, sent_at + 1, sizeof sent_at - sizeof sent_at[0]);
    sent_at[array_count(sent_at) - 1] = now;
    // notify-send reads the body as markup: a program's text must not carry tags (<a href>, <img src>)
    Buffer escaped = {0};
    for (const char *c = body; *c; c++)
    {
        if (*c == '&' || *c == '<' || *c == '>')
        {
            buffer_append_text(&escaped, *c == '&' ? "&amp;" : *c == '<' ? "&lt;" : "&gt;");
        }
        else
        {
            buffer_append_byte(&escaped, *c);
        }
    }
    buffer_append_byte(&escaped, 0);
    const char *argv[] = {"notify-send", "-a", "rextty", "--", title, (char *)escaped.p, NULL};
    process_spawn_detached(argv);
    buffer_free(&escaped);
}

static const char *activity_session_name(const char *session_id, char *buf, u64 n)
{
    if (!strcmp(session_id, app.session_id))
    {
        return app.session_label;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 count = session_list(scratch.arena, &v);
    copy_text(buf, n, "another session");
    for (s32 i = 0; i < count; i++)
    {
        if (!strcmp(v[i].id, session_id))
        {
            copy_text(buf, n, v[i].label);
        }
    }
    scratch_end(scratch);
    return buf;
}

// something out of sight needs you
static void activity_mark(Activity *a, const char *word, const char *detail_in)
{
    a->attention = true;
    // activity_session_name() may wait on the server, and events handled meanwhile can grow
    // app.activities: take what's needed first, then find the record again
    char sess[128], title[200], block[sizeof a->block_id], sid[sizeof a->session_id], detail_buf[512];
    copy_text(block, sizeof block, a->block_id);
    copy_text(sid, sizeof sid, a->session_id);
    const char *detail = detail_in ? (copy_text(detail_buf, sizeof detail_buf, detail_in), detail_buf) : NULL;
    const char *where = activity_session_name(sid, sess, sizeof sess);
    if (!(a = activity_find(block, false)))
    {
        return;
    }
    const char *who = a->rec[0].app[0] ? a->rec[0].app : a->program[0] ? a->program : "a program";
    for (s32 i = 0; i < a->record_count; i++)
    {
        if (a->rec[i].state == a->state && a->rec[i].app[0])
        {
            who = a->rec[i].app;
        }
    }
    snprintf(title, sizeof title, "%s · %s", who, word);
    notify(a->state == ACT_ERROR || a->state == ACT_BLOCKED, "%s in %s%s%s", title, where,
           detail && *detail ? ": " : "", detail ? detail : "");
    app.message_agent = a->state; // (a card of its own: messages.c)
    copy_text(app.message_agent_word, sizeof app.message_agent_word, word);
    char body[800];
    snprintf(body, sizeof body, "%s%s%s", detail ? detail : "", detail && *detail ? "\n" : "", where);
    activity_desktop_notify(title, body);
    app_title_mark_dirty();
}

// The name of a pane's foreground program as a person knows it: Claude Code runs from a file named after its
// version ("2.1.345"), so it is "claude" by the rule that saves and restores it.
static void activity_program_name(const Json *foreground, char *out, u64 size)
{
    copy_text(out, size, saved_is_claude(foreground) ? "claude" : json_get_str(foreground, "name", out));
}

#define PROGRESS_STALE_MS 15000.0 // (Ghostty's: a program that died mid-report doesn't leave its bar behind)

// clang-format off
static const char *const progress_words[] = {
    [PROGRESS_NONE] = "remove", [PROGRESS_SET] = "set", [PROGRESS_INDETERMINATE] = "indeterminate",
    [PROGRESS_PAUSE] = "pause", [PROGRESS_ERROR] = "error",
};
// clang-format on

static void activity_progress_changed(void)
{
    app.bar_dirty = true;
    app_title_mark_dirty();
    picker_refresh("tabs");
}

static void activity_on_progress(Activity *a, const Json *payload)
{
    const char *word = json_get_str(payload, "state", "remove");
    ProgressState state = PROGRESS_NONE;
    for (u64 i = 0; i < array_count(progress_words); i++)
    {
        if (!strcmp(word, progress_words[i]))
        {
            state = (ProgressState)i;
        }
    }
    s32 progress = json_get(payload, "progress") ? (s32)json_get_int(payload, "progress", 0, 0, 100) : -1;
    bool changed = state != a->progress_state || progress != a->progress;
    a->progress_state = state, a->progress = progress, a->progress_at = time_now_ms();
    if (changed)
    {
        activity_progress_changed();
    }
}

static void activity_command_finished(const Pane *p, f64 took_ms, bool has_exit_code, s32 exit_code)
{
    s32 seconds = app.opt.notify_command_seconds;
    bool in_sight = !p->in_other_tab && !strcmp(p->block_id, app.focused) && frontend_has_focus();
    if (!seconds || took_ms < seconds * 1000.0 || in_sight || activity_is_muted(p->block_id))
    {
        return;
    }
    const Activity *a = activity_find(p->block_id, false);
    const char *program = a && a->program[0] ? a->program : "a command";
    char title[160], took[32], body[256];
    s32 total = (s32)(took_ms / 1000);
    if (total >= 3600)
    {
        snprintf(took, sizeof took, "%dh %dm", total / 3600, total / 60 % 60);
    }
    else if (total >= 60)
    {
        snprintf(took, sizeof took, "%dm %ds", total / 60, total % 60);
    }
    else
    {
        snprintf(took, sizeof took, "%ds", total);
    }
    bool failed = has_exit_code && exit_code != 0;
    snprintf(title, sizeof title, "%s %s", program, failed ? "failed" : "finished");
    if (failed)
    {
        snprintf(body, sizeof body, "exit %d after %s · %s", exit_code, took, app.session_label);
    }
    else
    {
        snprintf(body, sizeof body, "after %s · %s", took, app.session_label);
    }
    LOG("command finished: %s, %s", title, body);
    activity_desktop_notify(title, body);
}

static const Activity *activity_tab_progress_of(const char *window_id)
{
    for (s32 i = 0; i < app.activity_count; i++)
    {
        const Activity *a = &app.activities[i];
        if (a->progress_state != PROGRESS_NONE && !strcmp(activity_window_in(app.view, a->block_id), window_id))
        {
            return a; // (the first: a tab has one program that reports, as a rule)
        }
    }
    return NULL;
}

static void activity_tab_progress(const char *window_id, char *out, u64 size)
{
    out[0] = 0;
    const Activity *a = activity_tab_progress_of(window_id);
    if (a)
    {
        char percent[16] = "";
        if (a->progress >= 0)
        {
            snprintf(percent, sizeof percent, "%d%%", a->progress);
        }
        switch (a->progress_state)
        {
            case PROGRESS_NONE:
                break;
            case PROGRESS_SET:
                snprintf(out, size, "%s", a->progress >= 0 ? percent : "…");
                break;
            case PROGRESS_INDETERMINATE:
                snprintf(out, size, "…");
                break;
            case PROGRESS_PAUSE:
                snprintf(out, size, "‖%s%s", *percent ? " " : "", percent);
                break;
            case PROGRESS_ERROR:
                snprintf(out, size, "✗%s%s", *percent ? " " : "", percent);
                break;
        }
    }
}

static void activity_tick(f64 now, f64 *wake)
{
    for (s32 i = 0; i < app.activity_count; i++)
    {
        Activity *a = &app.activities[i];
        if (a->progress_state == PROGRESS_NONE)
        {
            continue;
        }
        if (now >= a->progress_at + PROGRESS_STALE_MS)
        {
            a->progress_state = PROGRESS_NONE;
            activity_progress_changed();
        }
        else
        {
            *wake = MIN(*wake, a->progress_at + PROGRESS_STALE_MS);
        }
    }
}

static void activity_event(const char *session_id, const char *block_id, const char *name, const Json *pl)
{
    Activity *a = activity_find(block_id, true);
    if (session_id && *session_id)
    {
        copy_text(a->session_id, sizeof a->session_id, session_id);
    }
    bool visible = view_block_visible(block_id);
    if (!strcmp(name, "process_changed"))
    {
        const Json *fg = json_get(pl, "foreground");
        if (fg)
        {
            activity_program_name(fg, a->program, sizeof a->program);
        }
        const char *cwd = json_get_str(fg, "cwd", NULL);
        if (cwd)
        {
            copy_text(a->cwd, sizeof a->cwd, cwd);
        }
        return;
    }
    AutocmdArgs args = {0}; // (for the events: the pane and its session)
    copy_text(args.session, sizeof args.session, a->session_id);
    copy_text(args.pane, sizeof args.pane, block_id);
    if (!strcmp(name, "progress_report"))
    {
        activity_on_progress(a, pl);
        return;
    }
    if (!strcmp(name, "child_exited"))
    {
        if (a->progress_state != PROGRESS_NONE)
        {
            a->progress_state = PROGRESS_NONE; // (its program is gone: so is what it reported)
            activity_progress_changed();
        }
        a->exited = true;
        a->exit_code = (s32)json_get_int(pl, "exit_code", 0, INT32_MIN, INT32_MAX);
        args.exit_code = a->exit_code, args.has_exit_code = true;
        config_emit_later("pane_exited", &args);
        return;
    }
    if (!strcmp(name, "bell"))
    {
        config_emit_later("bell", &args);
        if (!visible && !activity_is_muted(block_id))
        {
            a->bell = true;
            a->at = time_now_ms();
            app_title_mark_dirty();
        }
        return;
    }
    if (!strcmp(name, "desktop_notification"))
    { // OSC 9 / 777 from a program
        if (!visible && !activity_is_muted(block_id))
        {
            const char *t = json_get_str(pl, "title", ""), *body = json_get_str(pl, "body", "");
            notify(false, "%s%s%s", t, *t && *body ? ": " : "", body);
            activity_desktop_notify(*t ? t : "rextty", body);
        }
        return;
    }
    bool removed = !strcmp(name, "program_status_removed");
    if (!removed && strcmp(name, "program_status_changed") != 0)
    {
        return;
    }
    const char *id = json_get_str(pl, "id", "");
    s32 i = 0;
    while (i < a->record_count && strcmp(a->rec[i].id, id) != 0)
    {
        i++;
    }
    s32 before = a->state;
    if (removed)
    {
        if (i < a->record_count)
        {
            a->rec[i] = a->rec[--a->record_count];
        }
    }
    else
    {
        if (i == a->record_count)
        {
            if (a->record_count == (s32)array_count(a->rec))
            {
                i = a->record_count - 1; // (full: the last goes)
            }
            else
            {
                a->record_count++;
            }
        }
        const Json *r = json_get(pl, "record");
        ActivityRecord *rec = &a->rec[i];
        copy_text(rec->id, sizeof rec->id, id);
        rec->state = activity_state_of(json_get_str(r, "state", "idle"));
        copy_text(rec->app, sizeof rec->app, json_get_str(r, "effective_app", json_get_str(r, "app", "")));
        copy_text(rec->msg, sizeof rec->msg, json_get_str(r, "msg", ""));
        copy_text(rec->kind, sizeof rec->kind, json_get_str(r, "kind", ""));
    }
    activity_fold(a);
    if (a->state == before)
    {
        return;
    }
    a->at = time_now_ms();
    app_title_mark_dirty();
    if (visible || removed || activity_is_muted(block_id))
    {
        return;
    }
    const char *msg = a->record_count ? a->rec[0].msg : "", *kind = "";
    for (s32 k = 0; k < a->record_count; k++)
    {
        if (a->rec[k].state == a->state)
        {
            msg = a->rec[k].msg, kind = a->rec[k].kind;
        }
    }
    if (a->state == ACT_BLOCKED)
    {
        activity_mark(a, activity_blocked_words(kind), msg);
    }
    else if (a->state == ACT_ERROR)
    {
        activity_mark(a, "failed", msg);
    }
    else if (a->state == ACT_DONE && (before == ACT_WORKING || before == ACT_BLOCKED))
    {
        activity_mark(a, "done", msg);
    }
}

static void activity_seen(void)
{
    bool changed = false;
    for (s32 i = 0; i < app.tab_mark_count; i++)
    { // an unread tab: its mark goes when it is shown again, after being left
        TabMark *mark = &app.tab_marks[i];
        bool shown = !strcmp(mark->window_id, app.active_tab);
        if (mark->unread && shown && mark->left)
        {
            mark->unread = false;
            changed = true;
        }
        mark->left |= !shown;
    }
    for (s32 i = 0; i < app.activity_count; i++)
    {
        Activity *a = &app.activities[i];
        if ((a->bell || a->attention) && view_block_visible(a->block_id))
        {
            a->bell = a->attention = false;
            changed = true;
        }
    }
    if (changed)
    {
        app_title_mark_dirty();
    }
}

static void activity_forget_session(const char *session_id)
{
    s32 k = 0;
    for (s32 i = 0; i < app.activity_count; i++)
    {
        if (strcmp(app.activities[i].session_id, session_id) != 0)
        {
            app.activities[k++] = app.activities[i];
        }
    }
    app.activity_count = k;
}

// A session's view changed: a closed pane's record goes (else its bell would stay on the title), and so does a
// closed tab's mark (else a muted one would keep activity_any_muted asking); a pane's tab is looked up again
// (it can have moved to another tab: activity_is_muted).
static void activity_forget_closed(const Json *view)
{
    const char *session_id = json_get_str(view, "session_id", "");
    s32 k = 0;
    for (s32 i = 0; i < app.activity_count; i++)
    {
        Activity *a = &app.activities[i];
        if (strcmp(a->session_id, session_id) != 0)
        {
            app.activities[k++] = *a;
        }
        else if (view_has_block(view, a->block_id))
        {
            a->window_id[0] = 0;
            app.activities[k++] = *a;
        }
    }
    app.activity_count = k;
    k = 0;
    const Json *tabs = json_get(view, "windows");
    for (s32 i = 0; i < app.tab_mark_count; i++)
    {
        const TabMark *mark = &app.tab_marks[i];
        bool kept = strcmp(mark->session_id, session_id) != 0;
        for (const Json *tab = tabs ? tabs->child : NULL; tab && !kept; tab = tab->next)
        {
            kept = !strcmp(json_get_str(tab, "window_id", ""), mark->window_id);
        }
        if (kept)
        {
            app.tab_marks[k++] = *mark;
        }
    }
    app.tab_mark_count = k;
}

static s32 activity_attention(void)
{
    s32 n = 0;
    for (s32 i = 0; i < app.activity_count; i++)
    {
        n += app.activities[i].bell || app.activities[i].attention;
    }
    return n;
}

static void activity_free(void)
{
    app.activity_count = 0; // (their room stays in the client's arena)
    choice_free();
}

// the activity picker: terminals that are doing something, most urgent first
static void activity_on_pick(void *context, s32 idx, const char *query)
{
    if (idx >= 0 && idx < choice.count)
    {
        char *sep = strchr(choice.ids[idx], ' '); // "session block"
        if (sep)
        {
            *sep = 0;
            navigation_defer_switch(choice.ids[idx], sep + 1);
        }
    }
    choice_free();
}

static s32 activity_compare(const void *x, const void *y)
{
    const Activity *a = *(Activity *const *)x, *b = *(Activity *const *)y;
    s32 ua = a->bell || a->attention, ub = b->bell || b->attention;
    if (a->state != b->state)
    {
        return b->state - a->state;
    }
    if (ua != ub)
    {
        return ub - ua;
    }
    return a->at < b->at ? 1 : a->at > b->at ? -1 : 0;
}

static s32 command_activity(Args *a)
{
    choice_begin();
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *s; // (first: waiting on the server can grow app.activities, which v points into)
    s32 ns = session_list(scratch.arena, &s);
    Activity **v = arena_push_array(scratch.arena, Activity *, app.activity_count);
    s32 n = 0;
    for (s32 i = 0; i < app.activity_count; i++)
    {
        if (app.activities[i].session_id[0] &&
            (app.activities[i].state != ACT_IDLE || app.activities[i].bell || app.activities[i].attention))
        {
            v[n++] = &app.activities[i];
        }
    }
    qsort(v, (u64)n, sizeof *v, activity_compare);
    for (s32 i = 0; i < n; i++)
    {
        const Activity *x = v[i];
        const char *sess = "?";
        for (s32 k = 0; k < ns; k++)
        {
            if (!strcmp(s[k].id, x->session_id))
            {
                sess = s[k].label;
            }
        }
        const char *who = x->program[0] ? x->program : "", *msg = "", *kind = "";
        for (s32 k = 0; k < x->record_count; k++)
        {
            if (x->rec[k].state == x->state)
            {
                if (x->rec[k].app[0])
                {
                    who = x->rec[k].app;
                }
                msg = x->rec[k].msg, kind = x->rec[k].kind;
            }
        }
        char line[512], id[200], why[200] = ""; // (a blocked program: what it waits for, before its message)
        if (x->state == ACT_BLOCKED && kind[0])
        {
            snprintf(why, sizeof why, "%s%s", activity_blocked_words(kind), msg[0] ? ": " : "");
        }
        snprintf(line, sizeof line, "%-8s %s%-14s %-16s %s%s", state_names[x->state], x->bell ? "🔔 " : "", sess, who,
                 why, msg);
        snprintf(id, sizeof id, "%s %s", x->session_id, x->block_id);
        choice_add(id, line);
    }
    scratch_end(scratch);
    if (choice_open("activity ", activity_on_pick, NULL))
    {
        notify(false, "no program is doing anything");
    }
    return 0;
}
