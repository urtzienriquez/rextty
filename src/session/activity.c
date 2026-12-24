// Activity: what the programs in every terminal say they're doing (OSC 7501), and the list of panes that need you.

static const char *const state_names[] = {"idle", "done", "working", "error", "blocked"};

// a terminal's shown state changed: the tabs and sessions in the bar, the panes' borders (activity_marks), the title,
// :sessions
static void activity_marks_changed(void)
{
    app.bar_dirty = true;
    app.layout_dirty = true;
    app_title_mark_dirty();
    picker_refresh("sessions"); // (an open :sessions shows each session's agents)
}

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

// the tab a block is in, from a session's view: the window whose layers hold it ("" if none); *position (if not NULL):
// that tab's place, 1 for the first (0 if none)
static const char *activity_window_in(const Json *view, const char *block_id, s32 *position)
{
    const Json *tab = json_first(view, "windows");
    s32 tab_position = 1;
    for (; tab && !view_tab_has_block(tab, block_id); tab = tab->next)
    {
        tab_position++;
    }
    if (position)
    {
        *position = tab ? tab_position : 0;
    }
    return json_get_str(tab, "window_id", "");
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
            copy_text(window_id, sizeof window_id, activity_window_in(app.view, block_id, NULL));
        }
        else
        {
            Buffer request = {0};
            session_payload(&request, a->session_id);
            Json *view = rex_call_sync(&app.rex, "session.view", (char *)request.p, 1000);
            buffer_free(&request);
            clear_error(); // (no view: not muted, as before)
            copy_text(window_id, sizeof window_id, activity_window_in(view, block_id, NULL));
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
        if (!strcmp(activity_window_in(app.view, app.activities[i].block_id, NULL), app.active_tab))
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

// (far more terminals than anyone has: a server can name any number)
#define MAX_ACTIVITIES 4096

// block_id's, made if it has none and make says so; NULL: it has none
static Activity *activity_find(const char *block_id, bool make)
{
    for (s32 i = 0; i < app.activity_count; i++)
    {
        if (!strcmp(app.activities[i].block_id, block_id))
        {
            return &app.activities[i];
        }
    }
    if (!make || app.activity_count >= MAX_ACTIVITIES)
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

static const char *activity_state_name(s32 state)
{
    return state_names[state];
}

static const Activity *activity_get(const char *block_id)
{
    return activity_find(block_id, false);
}

static bool activity_reports_as(const char *block_id, const char *app_name)
{
    const Activity *a = activity_get(block_id);
    for (s32 i = 0; a && i < a->record_count; i++)
    {
        if (!strcmp(a->rec[i].app, app_name))
        {
            return true;
        }
    }
    return false;
}

static const char *activity_who(const Activity *a)
{
    const char *who = a->record_count && a->rec[0].app[0] ? a->rec[0].app : a->program;
    for (s32 i = 0; i < a->record_count; i++)
    {
        if (a->rec[i].state == a->state && a->rec[i].app[0])
        {
            who = a->rec[i].app;
        }
    }
    return who;
}

static void activity_fold(Activity *a)
{
    a->state = ACT_IDLE;
    for (s32 i = 0; i < a->record_count; i++)
    {
        a->state = MAX(a->state, a->rec[i].state);
    }
    if (a->record_count)
    {
        copy_text(a->reporter, sizeof a->reporter, activity_who(a));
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
    const char *who = *activity_who(a) ? activity_who(a) : "a program";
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
    if (!watch_agent_name(foreground, out, size))
    { // (an agent that runs in node or python goes by its own name)
        copy_text(out, size, json_get_str(foreground, "name", out));
    }
}

#define ACTIVITY_TOLD_MS 5000.0   // (what a program notified of itself isn't told again within this)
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

static void activity_command_finished(const Pane *pane, f64 took_ms, bool has_exit_code, s32 exit_code)
{
    s32 seconds = app.opt.notify_command_seconds;
    bool in_sight = !strcmp(pane->block_id, app.focused_buffer) && frontend_has_focus();
    if (!seconds || took_ms < seconds * 1000.0 || in_sight || activity_is_muted(pane->block_id))
    {
        return;
    }
    const Activity *a = activity_find(pane->block_id, false);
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
    const Json *tab = view_tab_json(window_id);
    for (s32 i = 0; i < app.activity_count; i++)
    {
        const Activity *a = &app.activities[i];
        if (a->progress_state != PROGRESS_NONE && view_tab_shows(tab, a->block_id))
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

#define ACTIVITY_SPIN_MS 250.0 // (a working mark turns 4 times a second: it says alive without drawing the eye)

static s32 activity_spin; // the working marks' turn, while one is shown

static s32 activity_spin_frame(void)
{
    return activity_spin;
}

static void activity_tick(f64 now, f64 *wake)
{
    bool spinning = false;
    for (s32 i = 0; i < app.activity_count && app.opt.activity_marks && app.opt.bar && !spinning; i++)
    {
        spinning = activity_shown_state(&app.activities[i]) == ACT_WORKING;
    }
    if (spinning)
    {
        s32 frame = (s32)(now / ACTIVITY_SPIN_MS);
        if (frame != activity_spin)
        {
            activity_spin = frame;
            app.bar_dirty = true;
        }
        *wake = MIN(*wake, (frame + 1) * ACTIVITY_SPIN_MS);
    }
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

// a record as Rex gives it (program_status_changed's, program_status's): it replaces the one of its id
static void activity_set_record(Activity *a, const char *id, const Json *record)
{
    s32 i = 0;
    while (i < a->record_count && strcmp(a->rec[i].id, id) != 0)
    {
        i++;
    }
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
    ActivityRecord *rec = &a->rec[i];
    copy_text(rec->id, sizeof rec->id, id);
    rec->state = activity_state_of(json_get_str(record, "state", "idle"));
    copy_text(rec->app, sizeof rec->app, json_get_str(record, "effective_app", json_get_str(record, "app", "")));
    copy_text(rec->msg, sizeof rec->msg, json_get_str(record, "msg", ""));
    copy_text(rec->kind, sizeof rec->kind, json_get_str(record, "kind", ""));
}

// agent_changed: what the terminal's agent does now
static void activity_emit_agent(const Activity *a)
{
    AutocmdArgs args = {0};
    copy_text(args.session, sizeof args.session, a->session_id);
    copy_text(args.pane, sizeof args.pane, a->block_id);
    copy_text(args.agent, sizeof args.agent, a->reporter);
    copy_text(args.status, sizeof args.status, activity_state_word(a->block_id));
    autocmd_emit_later("agent_changed", &args);
}

// A terminal's state may have changed (its records did): its marks, and a note and a notification for what happened out
// of sight (tell). before: its state then. a can be elsewhere after (activity_mark may wait on the server).
static void activity_state_moved(Activity *a, s32 before, bool tell)
{
    char block_id[sizeof a->block_id];
    copy_text(block_id, sizeof block_id, a->block_id);
    activity_fold(a);
    // a program that says it is done (or failed) again ended again, though nothing changed in between (Rex keeps a
    // record until its shell's next prompt): its pane is not seen since
    bool ended_again = a->state == before && tell && (a->state == ACT_DONE || a->state == ACT_ERROR) && !a->unseen &&
                       !activity_is_seen(block_id);
    if (a->state == before && !ended_again)
    {
        return;
    }
    a->at = time_now_ms();
    a->unseen = false;
    activity_marks_changed();
    activity_emit_agent(a);
    if (a->state != ACT_IDLE && !a->tab_position && strcmp(a->session_id, app.session_id) != 0)
    {
        activity_session_changed(a->session_id); // (where it is, for the bar)
    }
    if (!tell)
    {
        return;
    }
    bool muted = activity_is_muted(block_id);
    if (!(a = activity_find(block_id, false))) // (activity_is_muted may wait on the server: the list can grow)
    {
        return;
    }
    // done or failed where you don't see it: its marks stay until you do (activity_is_seen; being shown isn't enough:
    // in NORMAL mode, on this pane or another, its end is easy to miss)
    a->unseen = (a->state == ACT_DONE || a->state == ACT_ERROR) && !muted && !activity_is_seen(block_id);
    if (view_block_visible(block_id) || muted || ended_again)
    {
        return; // (again: the mark, not another notification)
    }
    if (time_now_ms() < a->told_at + ACTIVITY_TOLD_MS)
    { // (its own notification said it)
        a->attention = true;
        app_title_mark_dirty();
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

static void activity_event(const char *session_id, const char *block_id, const char *name, const Json *pl)
{
    if (view_is_second(block_id))
    {
        return; // (it only holds a window's place)
    }
    Activity *a = activity_find(block_id, true);
    if (!a)
    {
        return;
    }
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
        if (fg)
        {
            watch_on_process(a, pl);
        }
        return;
    }
    if (!strcmp(name, "title_changed"))
    {
        watch_on_title(a, json_get_str(pl, "title", ""));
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
        if (a->state != ACT_IDLE || a->unseen)
        { // (what its programs said ended with them)
            bool was_idle = a->state == ACT_IDLE;
            a->record_count = 0;
            a->state = ACT_IDLE;
            if (!was_idle)
            {
                activity_emit_agent(a);
            }
            a->unseen = false;
            activity_marks_changed();
        }
        a->watch = (Watch){0}, a->agent[0] = 0;
        a->exited = true;
        a->exit_code = (s32)json_get_int(pl, "exit_code", 0, INT32_MIN, INT32_MAX);
        args.exit_code = a->exit_code, args.has_exit_code = true;
        autocmd_emit_later("buffer_exited", &args);
        return;
    }
    if (!strcmp(name, "bell"))
    {
        autocmd_emit_later("bell", &args);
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
            a->told_at = time_now_ms();
        }
        return;
    }
    bool removed = !strcmp(name, "program_status_removed");
    if (!removed && strcmp(name, "program_status_changed") != 0)
    {
        return;
    }
    s32 before = a->state;
    if (removed)
    { // (the records' ids: a shell back at its prompt takes its program's, Rex's "reason": "prompt")
        for (const Json *id = json_first(pl, "ids"); id; id = id->next)
        {
            for (s32 i = 0; i < a->record_count; i++)
            {
                if (id->type == J_STR && !strcmp(a->rec[i].id, id->s))
                {
                    a->rec[i] = a->rec[--a->record_count];
                    break;
                }
            }
        }
    }
    else
    {
        watch_forget(a); // (it speaks for itself)
        activity_set_record(a, json_get_str(pl, "id", ""), json_get(pl, "record"));
    }
    activity_state_moved(a, before, !removed);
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
        if (a->unseen && activity_is_seen(a->block_id))
        {
            a->unseen = false;
            activity_marks_changed();
        }
    }
    if (changed)
    {
        app_title_mark_dirty();
    }
}

static void activity_mark_seen(const char *block_id)
{
    Activity *a = activity_find(block_id, false);
    if (a && a->unseen)
    {
        a->unseen = false;
        activity_marks_changed();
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
    if (app.activity_count != k)
    {
        activity_marks_changed(); // (its badge in the bar goes with it)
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
        else if (view_has_block(view, a->block_id) || hidden_has(a->block_id) || strcmp(session_id, app.session_id))
        { // (one of another session that its view hasn't may be hidden: activity_forget_pane, when it ends)
            a->window_id[0] = 0;
            activity_window_in(view, a->block_id, &a->tab_position);
            copy_text(a->session_label, sizeof a->session_label, json_get_str(view, "label", ""));
            app.activities[k++] = *a;
        }
    }
    if (app.activity_count != k)
    {
        activity_marks_changed();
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

static void activity_forget_pane(const char *block_id)
{
    const Activity *a = activity_find(block_id, false);
    if (a)
    {
        s32 i = (s32)(a - app.activities);
        memmove(&app.activities[i], &app.activities[i + 1], sizeof *a * (u64)(app.activity_count - i - 1));
        app.activity_count--;
        activity_marks_changed();
    }
}

static s32 activity_shown_state(const Activity *a)
{
    switch (a->state)
    {
        case ACT_WORKING:
        case ACT_BLOCKED:
            return a->state;
        case ACT_DONE:
        case ACT_ERROR:
            return a->unseen ? a->state : ACT_IDLE;
        case ACT_IDLE:
            break;
    }
    return ACT_IDLE;
}

// You see what a pane's agent says: it has the focus in TERMINAL mode. In NORMAL mode the view stays where you
// put it (scrolled back, reading, searching), so an agent that ends there is not seen, even in the focused pane.
static bool activity_is_seen(const char *block_id)
{
    return app.mode == MODE_TERMINAL && !strcmp(block_id, app.focused_buffer);
}

static bool activity_needs_you(s32 state)
{
    return state == ACT_BLOCKED || state == ACT_DONE || state == ACT_ERROR;
}

static const char *activity_state_mark(s32 state)
{
    // clang-format off
    static const char *const marks[] = {
        [ACT_IDLE] = "", [ACT_DONE] = "\u2713", [ACT_WORKING] = "\u273B", [ACT_ERROR] = "\u2717", [ACT_BLOCKED] = "?",
    }; // ✓ ✻ ✗
    // clang-format on
    return marks[state];
}

static void activity_session_marks(const char *session_id, char *out, u64 size)
{
    static const s32 order[] = {ACT_BLOCKED, ACT_ERROR, ACT_DONE, ACT_WORKING};
    out[0] = 0;
    u64 used = 0;
    for (u64 k = 0; k < array_count(order); k++)
    {
        s32 count = 0;
        for (s32 i = 0; i < app.activity_count; i++)
        {
            const Activity *a = &app.activities[i];
            count += !strcmp(a->session_id, session_id) && activity_shown_state(a) == order[k];
        }
        if (count && used < size)
        {
            used += (u64)snprintf(out + used, size - used, "%s%s %d", used ? "  " : "", activity_state_mark(order[k]),
                                  count);
        }
    }
}

static s32 activity_urgency(s32 state)
{
    // clang-format off
    static const s32 urgency[] = {[ACT_IDLE] = 0, [ACT_WORKING] = 1, [ACT_DONE] = 2, [ACT_ERROR] = 2, [ACT_BLOCKED] = 3};
    // clang-format on
    return urgency[state];
}

static s32 activity_tab_state(const char *window_id)
{
    s32 state = ACT_IDLE;
    for (const Json *l = json_first(view_tab_json(window_id), "layers"); l; l = l->next)
    {
        for (const Json *b = json_first(l, "blocks"); b; b = b->next)
        {
            const Activity *a = activity_get(view_buffer_of(json_get_str(b, "block_id", "")));
            s32 shown = a ? activity_shown_state(a) : ACT_IDLE;
            state = activity_urgency(shown) > activity_urgency(state) ? shown : state;
        }
    }
    return state;
}

static s32 activity_compare_sessions(const void *x, const void *y)
{
    const ActivitySession *a = x, *b = y;
    if (activity_urgency(a->state) != activity_urgency(b->state))
    {
        return activity_urgency(b->state) - activity_urgency(a->state); // (in a short bar, the waiting ones stay)
    }
    return strcmp(a->label, b->label);
}

static s32 activity_sessions(ActivitySession *out, s32 max)
{
    s32 count = 0;
    for (s32 i = 0; i < app.activity_count; i++)
    {
        const Activity *a = &app.activities[i];
        s32 shown = activity_shown_state(a);
        if (!activity_needs_you(shown) || !a->session_id[0] || !a->session_label[0] ||
            !strcmp(a->session_id, app.session_id))
        {
            continue; // (a session not named yet is asked for: it shows once its view comes)
        }
        ActivitySession *session = NULL;
        for (s32 k = 0; k < count && !session; k++)
        {
            session = !strcmp(out[k].session_id, a->session_id) ? &out[k] : NULL;
        }
        if (!session)
        {
            if (count == max)
            {
                continue;
            }
            session = &out[count++];
            *session = (ActivitySession){0};
            copy_text(session->session_id, sizeof session->session_id, a->session_id);
            copy_text(session->label, sizeof session->label, a->session_label);
        }
        if (activity_urgency(shown) > activity_urgency(session->state))
        {
            session->state = shown, session->count = 0;
        }
        if (activity_urgency(shown) == activity_urgency(session->state))
        {
            if (!session->count++)
            {
                copy_text(session->block_id, sizeof session->block_id, a->block_id);
            }
        }
    }
    qsort(out, (u64)count, sizeof *out, activity_compare_sessions);
    return count;
}

// a terminal in the order ]a goes through them: the same from wherever it starts (were the session shown first, the
// order would change with each switch, and ]a go back and forth between two sessions)
typedef struct
{
    const Activity *activity;
    s32 urgency;
    s32 tab_position;
} ActivityStop;

static s32 activity_compare_stops(const void *x, const void *y)
{
    const ActivityStop *a = x, *b = y;
    if (a->urgency != b->urgency)
    {
        return b->urgency - a->urgency;
    }
    s32 by_session = strcmp(a->activity->session_label, b->activity->session_label);
    if (by_session)
    {
        return by_session;
    }
    if (a->tab_position != b->tab_position)
    {
        return a->tab_position - b->tab_position;
    }
    return strcmp(a->activity->block_id, b->activity->block_id);
}

// the focus to the terminal step places from the focused one in ]a's order, among those that need you (from outside it:
// the first, or the last)
static s32 activity_step(s32 step)
{
    ArenaTemp scratch = scratch_begin(NULL);
    ActivityStop *stops = arena_push_array(scratch.arena, ActivityStop, app.activity_count);
    s32 count = 0, working = 0;
    for (s32 i = 0; i < app.activity_count; i++)
    {
        const Activity *a = &app.activities[i];
        s32 shown = activity_shown_state(a);
        working += shown == ACT_WORKING;
        if (!activity_needs_you(shown) || !a->session_id[0])
        {
            continue;
        }
        ActivityStop *stop = &stops[count++];
        stop->activity = a;
        stop->urgency = activity_urgency(shown);
        stop->tab_position = a->tab_position;
        if (!strcmp(a->session_id, app.session_id))
        {
            activity_window_in(app.view, a->block_id, &stop->tab_position); // (as it is now)
        }
    }
    if (!count)
    {
        scratch_end(scratch);
        if (working)
        {
            notify(false, "no agent needs you (%d working: :activity lists them)", working);
        }
        else
        {
            notify(false, "no agent needs you");
        }
        return 0;
    }
    qsort(stops, (u64)count, sizeof *stops, activity_compare_stops);
    s32 here = -1;
    for (s32 i = 0; i < count && here < 0; i++)
    {
        here = !strcmp(stops[i].activity->block_id, app.focused_buffer) ? i : -1;
    }
    s32 next = here < 0 ? (step > 0 ? 0 : count - 1) : ((here + step) % count + count) % count;
    char session_id[96], block_id[96]; // (copies: the scratch goes before the switch)
    copy_text(session_id, sizeof session_id, stops[next].activity->session_id);
    copy_text(block_id, sizeof block_id, stops[next].activity->block_id);
    scratch_end(scratch);
    navigation_defer_switch(session_id, block_id);
    return 0;
}

static s32 command_activitynext(Args *a)
{
    return activity_step(1);
}

static s32 command_activityprevious(Args *a)
{
    return activity_step(-1);
}

// what a pane's programs last reported, asked for by activity_fetch: where the pane was, then
typedef struct
{
    char block_id[96];
    char session_id[96];
    char session_label[64];
    s32 tab_position;
} ActivityAsked;

static void activity_on_status(void *context, const Json *payload, const Json *error)
{
    const ActivityAsked *asked = context;
    const Json *records = json_get(payload, "records");
    if (error || !records || !records->child)
    {
        return; // (no record: nothing to show; a pane without an Activity still asks for its program when shown)
    }
    Activity *a = activity_find(asked->block_id, true);
    if (!a)
    {
        return;
    }
    copy_text(a->session_id, sizeof a->session_id, asked->session_id);
    copy_text(a->session_label, sizeof a->session_label, asked->session_label);
    a->tab_position = asked->tab_position;
    s32 before = a->state;
    a->record_count = 0;
    for (const Json *record = records->child; record; record = record->next)
    {
        activity_set_record(a, json_get_str(record, "id", ""), record);
    }
    activity_fold(a); // (no note or mark: what happened before rextty attached is not known)
    if (a->state != before)
    {
        a->at = time_now_ms();
        activity_marks_changed();
    }
}

// which program is in front: an agent that reports nothing is watched from now on
static void activity_on_front(void *context, const Json *payload, const Json *error)
{
    const ActivityAsked *asked = context;
    char agent[32];
    bool found = !error && watch_agent_name(json_get(payload, "foreground"), agent, sizeof agent);
    for (const Json *process = json_first(payload, "ancestors"); process && !error && !found; process = process->next)
    {
        found = watch_agent_name(process, agent, sizeof agent);
    }
    if (!found)
    {
        return;
    }
    activity_event(asked->session_id, asked->block_id, "process_changed", payload);
    Activity *a = activity_find(asked->block_id, true);
    if (!a)
    {
        return;
    }
    copy_text(a->session_label, sizeof a->session_label, asked->session_label);
    a->tab_position = asked->tab_position;
    a->watch.started_at = 0;
}

static void activity_fetch(void)
{
    ArenaTemp scratch = scratch_begin(NULL);
    PaneInfo *panes;
    s32 count = target_pane_list(scratch.arena, NULL, &panes);
    clear_error(); // (no list: the marks come as the programs report)
    for (s32 i = 0; i < count; i++)
    {
        ActivityAsked asked = {0};
        copy_text(asked.block_id, sizeof asked.block_id, panes[i].block_id);
        copy_text(asked.session_id, sizeof asked.session_id, panes[i].session_id);
        copy_text(asked.session_label, sizeof asked.session_label, panes[i].session_name);
        asked.tab_position = panes[i].tab_index - app.opt.tab_base_index + 1;
        Buffer request = {.arena = scratch.arena};
        pane_block_method_payload(&request, asked.session_id, asked.block_id, "program_status", "{}");
        rex_call_with(&app.rex, "block.method", (char *)request.p, activity_on_status, NULL, &asked, sizeof asked);
        request = (Buffer){.arena = scratch.arena};
        pane_block_method_payload(&request, asked.session_id, asked.block_id, "process", "{}");
        rex_call_with(&app.rex, "block.method", (char *)request.p, activity_on_front, NULL, &asked, sizeof asked);
    }
    scratch_end(scratch);
}

static void activity_on_session_view(void *context, const Json *view, const Json *error)
{
    if (!error && view && strcmp(json_get_str(view, "session_id", ""), app.session_id) != 0)
    { // (the shown session's own view is app.view, kept by view_apply)
        activity_forget_closed(view);
        activity_marks_changed();
    }
}

static void activity_session_changed(const char *session_id)
{
    bool shown = false; // (only a session whose panes the bar shows is worth asking)
    for (s32 i = 0; i < app.activity_count && !shown; i++)
    {
        const Activity *a = &app.activities[i];
        shown = !strcmp(a->session_id, session_id) && (a->state != ACT_IDLE || a->unseen);
    }
    if (!shown || !strcmp(session_id, app.session_id))
    {
        return;
    }
    Buffer request = {0};
    session_payload(&request, session_id);
    rex_call(&app.rex, "session.view", (char *)request.p, activity_on_session_view, NULL);
    buffer_free(&request);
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
static void activity_on_pick(s32 index)
{
    char *sep = strchr(choice.ids[index], ' '); // "session block"
    if (sep)
    {
        *sep = 0;
        navigation_defer_switch(choice.ids[index], sep + 1);
    }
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
        const char *who = activity_who(x), *msg = "", *kind = "";
        for (s32 k = 0; k < x->record_count; k++)
        {
            if (x->rec[k].state == x->state)
            {
                msg = x->rec[k].msg, kind = x->rec[k].kind;
            }
        }
        char line[512], state[32], id[200], why[200] = ""; // (a blocked program: what it waits for, before its message)
        if (x->state == ACT_BLOCKED && kind[0])
        {
            snprintf(why, sizeof why, "%s%s", activity_blocked_words(kind), msg[0] ? ": " : "");
        }
        snprintf(state, sizeof state, "%s%s", state_names[x->state], x->bell ? " 🔔" : "");
        snprintf(line, sizeof line, "%s%s", why, msg);
        snprintf(id, sizeof id, "%s %s", x->session_id, x->block_id);
        Buffer row = {.arena = choice.arena};
        picker_cell(&row, state);
        picker_cell(&row, sess);
        picker_cell(&row, who);
        picker_cell(&row, line);
        buffer_append_byte(&row, 0);
        choice_add(id, (char *)row.p);
    }
    scratch_end(scratch);
    choice_align("state\tsession\tprogram\tmessage");
    return choice_open("activity ", activity_on_pick, NULL, "no program is doing anything");
}
