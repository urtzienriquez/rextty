// The commands of sessions and tabs, and of rextty itself (:detach, :reload, :redraw…): what the `:` table in
// command_line.c runs.

static const char *command_arg(Args *a, s32 i)
{
    return i < a->argc ? a->argv[i] : NULL;
}

// the command line's text after its first words (a program to run after a direction), "" when nothing follows
static const char *command_text_after(Args *a, s32 words)
{
    const char *text = a->rest ? a->rest : "";
    for (s32 i = 0; i < words; i++)
    {
        text += strspn(text, " \t");
        text += strcspn(text, " \t");
    }
    return text + strspn(text, " \t");
}

static const char *command_arg_or_count(Args *a, s32 i, char *buffer, u64 size)
{
    if (command_arg(a, i))
    {
        return command_arg(a, i);
    }
    if (!a->has_count)
    {
        return NULL;
    }
    if (a->count == COMMAND_COUNT_LAST)
    {
        return "$";
    }
    snprintf(buffer, size, "%d", a->count);
    return buffer;
}

static s32 command_detach(Args *a)
{
    snprintf(app.exit_msg, sizeof app.exit_msg, "detached from %s", app.session_label);
    app.quit = true;
    return 0;
}

// closes a session (:undo brings it back); -1 with an error
static s32 session_close(const char *id, bool force)
{
    char label[160] = "", found[96];
    if (!strcmp(id, app.session_id))
    {
        copy_text(label, sizeof label, app.session_label);
    }
    else
    {
        session_find_labeled(id, found, sizeof found, label, sizeof label);
        clear_error(); // (no answer: the close says what is wrong)
    }
    if (closing_session(id, label, force))
    {
        prefix_error("%s: ", label);
        return -1;
    }
    bool current = !strcmp(id, app.session_id); // (now: an autocmd can have shown another)
    Buffer b = {0};
    session_payload(&b, id);
    // (a connection may only destroy a session it's attached to)
    Json *r = current ? NULL : rex_call_sync(&app.rex, "session.attach", (char *)b.p, 10000);
    json_free(r);
    if (app.opt.undo_seconds > 0)
    { // (:undo brings it back, programs and all)
        b.len--;
        buffer_printf(&b, ",\"undoable_for_secs\":%d}", app.opt.undo_seconds);
    }
    r = rex_call_sync(&app.rex, "session.destroy", (char *)b.p, 10000);
    buffer_free(&b);
    if (!r)
    {
        prefix_error("%s: ", label);
        return -1;
    }
    json_free(r);
    hidden_note_close(id, label);
    if (current)
    {
        session_gone();
    }
    return 0;
}

static void session_close_now(const char *id, bool force)
{
    bool current = !strcmp(id, app.session_id);
    if (session_close(id, force))
    {
        notify_failure("sessionclose");
    }
    else if (!current)
    {
        notify(false, "closed the session");
    }
}

static void session_on_confirm_close(void *context, s32 index, const char *text, const char *key)
{
    if (text && (text[0] == 'y' || text[0] == 'Y'))
    {
        session_close_now(context, false);
    }
}

static s32 command_sessionclose(Args *a)
{
    char id[96], label[160];
    const char *name = a->rest;
    if (name)
    {
        if (session_find_labeled(name, id, sizeof id, label, sizeof label))
        {
            fail("no session %s", name);
            return -1;
        }
    }
    else
    {
        snprintf(id, sizeof id, "%s", app.session_id);
        snprintf(label, sizeof label, "%s", app.session_label);
    }
    if (a->bang || !app.opt.confirm_kill)
    {
        session_close_now(id, a->bang);
        return 0;
    }
    char q[320], hidden[64] = "";
    if (!strcmp(id, app.session_id) && app.hidden_count)
    {
        snprintf(hidden, sizeof hidden, " (%d hidden buffer%s too)", app.hidden_count,
                 app.hidden_count == 1 ? "" : "s");
    }
    snprintf(q, sizeof q, "close session %s and its programs%s? (y/n) ", label, hidden);
    prompt_open(q, NULL, true, session_on_confirm_close, id, strlen(id) + 1);
    return 0;
}

static void server_stop_now(bool force)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *sessions;
    s32 count = session_list(scratch.arena, &sessions), stopped = 0;
    clear_error(); // (no answer: server_stop says so)
    for (s32 i = 0; i < count && !stopped; i++)
    {
        stopped = closing_session(sessions[i].id, sessions[i].label, force);
    }
    scratch_end(scratch);
    if (stopped)
    {
        notify_failure("serverstop");
        return;
    }
    app.stopping = true;
    if (server_stop(&app.rex))
    {
        app.stopping = false;
        notify_failure("serverstop");
        return;
    }
    snprintf(app.exit_msg, sizeof app.exit_msg, "stopped the Rex server");
    app.quit = true;
}

static void server_on_confirm_stop(void *context, s32 index, const char *text, const char *key)
{
    if (text && (text[0] == 'y' || text[0] == 'Y'))
    {
        server_stop_now(false);
    }
}

static s32 command_serverstop(Args *a)
{
    if (a->bang || !app.opt.confirm_kill)
    {
        server_stop_now(a->bang);
    }
    else
    {
        prompt_open("close every session and stop the Rex server? (y/n) ", NULL, true, server_on_confirm_stop, NULL, 0);
    }
    return 0;
}

static s32 session_new(const char *name)
{
    char id[96];
    if (session_find_or_create(name, id, sizeof id))
    {
        return -1;
    }
    return session_switch(id);
}

static void session_on_new_name(void *context, s32 index, const char *text, const char *key)
{
    if (text && *text && session_new(text))
    {
        notify_failure("sessionnew");
    }
}

static s32 command_sessionnew(Args *a)
{
    if (a->rest && *a->rest)
    {
        return session_new(a->rest);
    }
    prompt_open("new session: ", NULL, false, session_on_new_name, NULL, 0);
    return 0;
}

static s32 command_session(Args *a)
{
    char id[96];
    if (!a->rest || !*a->rest)
    {
        fail("session: a name or # (:sessions chooses one)");
        return -1;
    }
    bool previous = !strcmp(a->rest, "#"); // (as :buffer # and :tabnext #)
    if (session_find_id(previous ? app.previous_session : a->rest, id, sizeof id))
    {
        fail(previous ? "session: no session was shown before this one" : "session: no session %s", a->rest);
        return -1;
    }
    return session_switch(id);
}

// the sessions, to choose one (ctrl-x closes it, ctrl-r renames it)
static s32 command_sessions(Args *a)
{
    ui_pick_session();
    return 0;
}

static s32 session_cycle(s32 step)
{
    ArenaTemp scratch = scratch_begin(NULL);
    SessionInfo *v;
    s32 n = session_list(scratch.arena, &v), cur = 0;
    if (n <= 1)
    {
        scratch_end(scratch);
        return 0;
    }
    for (s32 i = 0; i < n; i++)
    {
        if (!strcmp(v[i].id, app.session_id))
        {
            cur = i;
        }
    }
    char id[96];
    snprintf(id, sizeof id, "%s", v[((cur + step) % n + n) % n].id);
    scratch_end(scratch);
    return session_switch(id);
}

static s32 command_sessionnext(Args *a)
{
    return session_cycle(1);
}
static s32 command_sessionprevious(Args *a)
{
    return session_cycle(-1);
}
static void session_rename(const char *name)
{
    session_call_ids("session.set_label", "label", name, NULL, NULL);
}

static void session_on_rename(void *context, s32 index, const char *text, const char *key)
{
    if (text && *text)
    {
        session_rename(text);
    }
}

static s32 command_sessionrename(Args *a)
{
    if (a->rest && *a->rest)
    {
        session_rename(a->rest);
    }
    else
    {
        prompt_open("rename session: ", app.session_label, false, session_on_rename, NULL, 0);
    }
    return 0;
}

// the index of the tab shown (-1: none)
static s32 tab_index_of(const char *id)
{
    for (s32 i = 0; i < app.tab_count; i++)
    {
        if (!strcmp(app.tabs[i].id, id))
        {
            return i;
        }
    }
    return -1;
}

static s32 tab_current_index(void)
{
    return tab_index_of(app.active_tab);
}

// a tab as Neovim's tab commands name one: N (counting from 'tab_base_index', as the bar), +N or -N from this one
// (+ and -: one), $ the last, # the one shown before; its index, or -1 (and fail)
static s32 tab_index_named(const char *word)
{
    s32 current = tab_current_index(), index;
    char *end;
    if (!strcmp(word, "$"))
    {
        index = app.tab_count - 1;
    }
    else if (!strcmp(word, "#"))
    {
        for (index = app.tab_count - 1; index >= 0 && strcmp(app.tabs[index].id, app.previous_tab); index--)
        {
        }
        if (index < 0)
        {
            fail("no tab shown before this one");
            return -1;
        }
    }
    else if (*word == '+' || *word == '-')
    {
        s64 steps = word[1] ? strtol(word + 1, &end, 10) : 1;
        if ((word[1] && *end) || steps < 0)
        {
            fail("no tab %s", word);
            return -1;
        }
        index = (s32)MAX(MIN(current + (*word == '+' ? steps : -steps), INT32_MAX), -1);
    }
    else
    {
        s64 number = strtol(word, &end, 10);
        if (end == word || *end)
        {
            fail("no tab %s (N, +N, -N, $ or #)", word);
            return -1;
        }
        index = (s32)MAX(MIN(number - app.opt.tab_base_index, INT32_MAX), -1);
    }
    if (index < 0 || index >= app.tab_count)
    {
        fail("no tab %s", word);
        return -1;
    }
    return index;
}

// a new tab goes after tab N ($: last, one before the first: first), as Neovim's :Ntabnew; else after this one
static s32 command_tabnew(Args *a)
{
    s32 after = tab_current_index();
    if (a->has_count)
    {
        after = a->count == COMMAND_COUNT_LAST ? app.tab_count - 1 : a->count - app.opt.tab_base_index;
    }
    after = MAX(after, -1);
    Buffer b = {0};
    buffer_append_text(&b, "\"focus\":true");
    if (a->rest && *a->rest)
    {
        json_kv(&b, "window_label", a->rest);
    }
    // (Rex adds it at the end: shell_new moves it before the tab after it)
    shell_new("session.new_window", (char *)b.p, NULL, after + 1 < app.tab_count ? app.tabs[after + 1].id : NULL, NULL);
    buffer_free(&b);
    return 0;
}

static void tab_focus_id(const char *id)
{
    view_focus(id, NULL);
}

// steps tabs on or back, round from the last to the first (as Vim's gt and N gT)
static void tab_focus_step(s32 steps)
{
    s32 n = app.tab_count, i = tab_current_index();
    if (n > 1 && i >= 0)
    {
        tab_focus_id(app.tabs[((i + steps) % n + n) % n].id);
    }
    else if (n > 1)
    {
        session_call(steps > 0 ? "session.focus_next_window" : "session.focus_previous_window", NULL);
    }
}

// :tabnext: the next tab; :tabnext N (or :Ntabnext, Ngt), +N, -N, $, #: that tab
static s32 command_tabnext(Args *a)
{
    char count[16];
    const char *word = command_arg_or_count(a, 1, count, sizeof count);
    if (!word)
    {
        tab_focus_step(1);
        return 0;
    }
    s32 i = tab_index_named(word);
    if (i < 0)
    {
        return -1;
    }
    tab_focus_id(app.tabs[i].id);
    return 0;
}

// :tabprevious [N] (or :Ntabprevious, N gT): N tabs back
static s32 command_tabprevious(Args *a)
{
    char count[16], *end;
    const char *word = command_arg_or_count(a, 1, count, sizeof count);
    s64 steps = word ? strtol(word, &end, 10) : 1;
    if (word && (end == word || *end || steps < 1))
    {
        fail("tabprevious: N, a number of tabs");
        return -1;
    }
    tab_focus_step(-(s32)(MIN(steps, 99999) % MAX(app.tab_count, 1)));
    return 0;
}

static s32 command_tabfirst(Args *a)
{
    if (app.tab_count)
    {
        tab_focus_id(app.tabs[0].id);
    }
    return 0;
}

static s32 command_tablast(Args *a)
{
    if (app.tab_count)
    {
        tab_focus_id(app.tabs[app.tab_count - 1].id);
    }
    return 0;
}

static void tab_rename(const char *name)
{
    session_call_ids("session.set_window_label", "label", name, "window_id", app.active_tab);
}

static void tab_on_rename(void *context, s32 index, const char *text, const char *key)
{
    if (text && *text)
    {
        tab_rename(text);
    }
}

static s32 command_tabrename(Args *a)
{
    if (a->rest && *a->rest)
    {
        tab_rename(a->rest);
        return 0;
    }
    char cur[160] = "", tmp[160];
    s32 current = tab_current_index();
    if (current >= 0)
    {
        snprintf(cur, sizeof cur, "%s", tab_name(&app.tabs[current], tmp, sizeof tmp));
    }
    prompt_open("rename tab: ", cur, false, tab_on_rename, NULL, 0);
    return 0;
}

static void command_close_tab(const char *id)
{
    Buffer b = {0};
    buffer_append_text(&b, "\"window_id\":");
    json_quote_str(&b, id);
    if (app.opt.undo_seconds > 0)
    {
        buffer_printf(&b, ",\"undoable_for_secs\":%d", app.opt.undo_seconds);
    }
    session_call("session.close_window", (char *)b.p);
    hidden_note_close("", "");
    buffer_free(&b);
}

// :tabclose [N|+N|-N|$|#] (or :Ntabclose): this tab, or that one. Closing the one shown goes to the tab on its
// right (the last's: on its left), as Neovim's (its 'tabclose' empty)
static s32 tab_close(const char *tab_id, bool force)
{
    char id[96];
    copy_text(id, sizeof id, tab_id);
    if (closing_tabs(id, NULL, force))
    {
        return -1;
    }
    s32 current = tab_current_index(), i = tab_index_of(id); // (the autocmds can have changed the tabs)
    if (i < 0)
    {
        return 0;
    }
    if (i == current && app.tab_count > 1)
    {
        tab_focus_id(app.tabs[i + 1 < app.tab_count ? i + 1 : i - 1].id);
    }
    hidden_close_tab(id, force); // (the tabs can have moved)
    return 0;
}

static s32 command_tabclose(Args *a)
{
    char count[16];
    const char *word = command_arg_or_count(a, 1, count, sizeof count);
    s32 i = word ? tab_index_named(word) : tab_current_index();
    return i >= 0 ? tab_close(app.tabs[i].id, a->bang) : word ? -1 : 0;
}

// :tabonly [N|+N|-N|$|#] (or :Ntabonly): close every tab but this one, or that one
static s32 command_tabonly(Args *a)
{
    char count[16];
    const char *word = command_arg_or_count(a, 1, count, sizeof count);
    s32 keep = word ? tab_index_named(word) : tab_current_index();
    if (keep < 0)
    {
        return word ? -1 : 0;
    }
    char id[96];
    copy_text(id, sizeof id, app.tabs[keep].id);
    if (closing_tabs(NULL, id, a->bang))
    {
        return -1;
    }
    keep = tab_index_of(id); // (the autocmds can have changed the tabs)
    if (keep < 0)
    {
        return 0;
    }
    if (keep != tab_current_index())
    {
        tab_focus_id(app.tabs[keep].id);
    }
    for (s32 i = 0; i < app.tab_count; i++)
    {
        if (strcmp(app.tabs[i].id, id))
        {
            hidden_close_tab(app.tabs[i].id, a->bang);
        }
    }
    return 0;
}

static s32 command_split_side(const char *word, const char **direction, const char **side)
{
    static const struct
    {
        const char *words[3], *direction, *side;
    } sides[] = {
        {{"right", "h", "horizontal"}, "horizontal", "after"},
        {{"left"}, "horizontal", "before"},
        {{"down", "v", "vertical"}, "vertical", "after"},
        {{"up"}, "vertical", "before"},
    };
    for (u64 i = 0; i < array_count(sides); i++)
    {
        for (u64 k = 0; k < array_count(sides[i].words); k++)
        {
            if (sides[i].words[k] && !strcmp(sides[i].words[k], word))
            {
                *direction = sides[i].direction, *side = sides[i].side;
                return 0;
            }
        }
    }
    return -1;
}

// :split, :vsplit, :new and :vnew, Neovim's: a window beside the focused one, on the same buffer (:split, :vsplit), or
// with a new shell (:new, :vnew). A direction may come first, and a program to run in it after.
static s32 command_split_window(Args *a, const char *dir, bool same_buffer)
{
    const char *direction, *side, *word = command_arg(a, 1);
    bool has_direction = word && (!strcmp(word, "auto") || !command_split_side(word, &direction, &side));
    dir = has_direction ? word : dir;
    if (!strcmp(dir, "auto"))
    { // the longer side (a cell is about twice as tall as wide)
        Pane *pane = pane_focused();
        dir = pane && pane->w < pane->h * 2 ? "down" : "right";
    }
    command_split_side(dir, &direction, &side);
    const char *program = has_direction ? command_text_after(a, 1) : a->rest;
    if (same_buffer && app.focused[0] && (!program || !*program))
    {
        view_show_beside(app.focused_buffer, direction, side);
        return 0;
    }
    Buffer b = {0};
    buffer_printf(&b, "\"direction\":\"%s\",\"side\":\"%s\",\"focus\":true,", direction, side);
    if (app.focused[0])
    {
        buffer_append_text(&b, "\"anchor_id\":"), json_quote_str(&b, app.focused);
    }
    else
    {
        buffer_append_text(&b, "\"window_id\":"), json_quote_str(&b, app.active_tab);
    }
    shell_new("session.new_split", (char *)b.p, program, NULL, NULL);
    buffer_free(&b);
    return 0;
}

static s32 command_split(Args *a)
{
    return command_split_window(a, "down", true);
}

static s32 command_vsplit(Args *a)
{
    return command_split_window(a, "right", true);
}

static s32 command_new(Args *a)
{
    return command_split_window(a, "down", false);
}

static s32 command_vnew(Args *a)
{
    return command_split_window(a, "right", false);
}

// :terminal [PROGRAM], Neovim's: a new shell in this window; the buffer it showed is hidden
static s32 command_terminal(Args *a)
{
    if (!app.focused[0])
    {
        return command_run("tabnew");
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"direction\":\"horizontal\",\"side\":\"after\",\"focus\":true");
    json_kv(&b, "anchor_id", app.focused);
    shell_new("session.new_split", (char *)b.p, a->rest, NULL, app.focused);
    buffer_free(&b);
    return 0;
}

static s32 command_direction_arg(Args *a)
{ // 0 left 1 down 2 up 3 right
    static const char *const dirs[] = {"left", "down", "up", "right"};
    const char *d = command_arg(a, 1);
    for (s32 i = 0; d && i < 4; i++)
    {
        if (!strcmp(d, dirs[i]) || (d[0] == "hjkl"[i] && !d[1]))
        {
            return i;
        }
    }
    fail("%s: left, down, up or right%s", a->argv[0],
         !strcmp(a->argv[0], "windowfocus") ? ", next, previous, first or last" : "");
    return -1;
}

// the tab's first pane, top left (Neovim's <C-w>t), or its last, bottom right (<C-w>b); NULL: none
static const char *pane_at_corner(bool last)
{
    const Pane *found = NULL;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        const Pane *pane = app.panes[i];
        if (pane->z || pane->w <= 0 || pane->h <= 0)
        {
            continue; // (a float, or out of sight)
        }
        if (!found)
        {
            found = pane;
            continue;
        }
        s32 order = pane->y != found->y ? pane->y - found->y : pane->x - found->x; // (rows first, then columns)
        if (last ? order > 0 : order < 0)
        {
            found = pane;
        }
    }
    return found ? found->block_id : NULL;
}

static s32 command_windowfocus(Args *a)
{
    static const char *const dirs[] = {"left", "down", "up", "right"};
    const char *which = command_arg(a, 1);
    if (which && (!strcmp(which, "first") || !strcmp(which, "last")))
    {
        const char *id = pane_at_corner(which[0] == 'l');
        if (id)
        {
            pane_focus_block(id);
        }
        return 0;
    }
    if (which && (!strcmp(which, "next") || !strcmp(which, "+")))
    {
        const char *next = view_block_after(1); // (after the last: the first, as Neovim's <C-w>w)
        next ? pane_focus_block(next) : session_call("session.focus_next_pane", "\"wrap\":true");
        return 0;
    }
    if (which && !strcmp(which, "#"))
    {
        const Pane *before = pane_focused_before();
        if (!before)
        {
            fail("windowfocus: no other window had the focus in this tab");
            return -1;
        }
        pane_focus_block(before->block_id);
        return 0;
    }
    if (which && (!strcmp(which, "previous") || !strcmp(which, "-")))
    {
        const char *before = view_block_after(-1);
        before ? pane_focus_block(before) : session_call("session.focus_previous_pane", "\"wrap\":true");
        return 0;
    }
    s32 d = command_direction_arg(a);
    if (d < 0)
    {
        return -1;
    }
    Pane *from = pane_focused(), *to = from && !from->z ? pane_to_focus(from, d) : NULL;
    if (to)
    {
        pane_focus_block(to->block_id);
        return 0;
    }
    char extra[64];
    snprintf(extra, sizeof extra, "\"direction\":\"%s\",\"wrap\":false", dirs[d]);
    session_call("session.focus_direction", extra);
    return 0;
}

// alt+h/j/k/l: Neovim (or vim) gets the key, in either mode, and moves between its own
// windows; at its edge it asks rextty to move on (rex -C rextty do pane.focus ...)
static s32 command_windownavigate(Args *a)
{
    if (key_focused_runs_vim() && app_pass_key())
    {
        navigation_may_hand_back(pane_focused());
        normal_follow_answer(app.navigate_until); // (NORMAL mode's cursor goes to the window Neovim goes to)
        return 0;
    }
    return command_windowfocus(a);
}

// the focused window n cells taller (or wider), n < 0: shorter, by the border of its split
static void pane_grow_focused(bool width, s32 n)
{
    Pane *pane = pane_focused();
    s32 i = pane ? mouse_divider_at(pane, width) : -1;
    if (i < 0)
    {
        return;
    }
    const Divider *d = &app.divs[i];
    bool border_after = width ? pane->x + pane->w <= d->x : pane->y + pane->h <= d->y;
    n = border_after ? n : -n;
    pane_resize_focused(width ? n : 0, width ? 0 : n);
}

// Neovim's :resize [+-]N: the window N cells high (or wide), or N more or less (N: also the count before; else 1)
static s32 command_resize_to(Args *a, bool width)
{
    const char *word = command_arg(a, 1);
    char sign = word && (*word == '+' || *word == '-') ? *word++ : 0, *end;
    s64 n = word && *word ? strtol(word, &end, 10) : sign ? (a->has_count ? a->count : 1) : 0;
    const Pane *pane = pane_focused();
    if ((word && *word && *end) || n <= 0)
    {
        fail(width ? "vertical resize: N, +N or -N" : "resize: left, down, up or right, or N, +N or -N");
        return -1;
    }
    n = MIN(n, 10000); // (past any screen)
    if (pane)
    {
        pane_grow_focused(width, sign ? (sign == '+' ? (s32)n : -(s32)n) : (s32)n - (width ? pane->w : pane->h));
    }
    return 0;
}

static s32 command_resize(Args *a)
{
    if (command_arg(a, 1) && strchr("+-0123456789", command_arg(a, 1)[0]))
    {
        return command_resize_to(a, false);
    }
    s32 d = command_direction_arg(a);
    if (d < 0)
    {
        return -1;
    }
    s64 n = command_arg(a, 2) ? strtol(command_arg(a, 2), NULL, 10)
            : a->has_count    ? a->count
                              : app.opt.window_resize_step;
    if (n <= 0)
    {
        n = app.opt.window_resize_step;
    }
    n = MIN(n, 10000); // (past any screen; a + n can't overflow)
    static const s32 dx[] = {-1, 0, 0, 1}, dy[] = {0, 1, -1, 0};
    pane_resize_focused(dx[d] * (s32)n, dy[d] * (s32)n);
    return 0;
}

// the command after a modifier (:vertical resize +5): its whole name, and its own arguments
static s32 command_modified(const Args *a, char *name, u64 size, Args *next)
{
    *next = *a;
    next->argc = MAX(a->argc - 1, 0);
    memmove(next->argv, a->argv + 1, (u64)next->argc * sizeof *next->argv);
    next->rest = command_text_after(next, 1);
    name[0] = 0;
    return next->argc ? command_resolve(next->argv[0], name, size) : 0;
}

static s32 command_vertical(Args *a)
{
    char name[64];
    Args next;
    if (command_modified(a, name, sizeof name, &next))
    {
        return -1;
    }
    if (!strcmp(name, "resize"))
    {
        return command_resize_to(&next, true);
    }
    if (!strcmp(name, "split") || !strcmp(name, "new"))
    {
        return name[0] == 's' ? command_vsplit(&next) : command_vnew(&next);
    }
    fail("vertical: resize, split or new");
    return -1;
}

static s32 command_tab(Args *a)
{
    char name[64];
    Args next;
    if (command_modified(a, name, sizeof name, &next))
    {
        return -1;
    }
    if (strcmp(name, "split") != 0 || next.argc > 1)
    {
        fail("tab: split (:tabnew opens a tab with a new shell)");
        return -1;
    }
    if (app.focused[0])
    {
        view_show_in_tab(app.focused_buffer);
    }
    return 0;
}

static s32 command_windowzoom(Args *a)
{
    if (!app.focused[0])
    {
        return 0;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\"zoom\":null");
    json_kv(&b, "block_id", app.focused);
    session_call("session.zoom_block", (char *)b.p);
    buffer_free(&b);
    return 0;
}

static void command_close_block(const char *id)
{
    Buffer b = {0};
    buffer_append_text(&b, "\"block_id\":");
    json_quote_str(&b, id);
    if (app.opt.undo_seconds > 0)
    {
        buffer_printf(&b, ",\"undoable_for_secs\":%d", app.opt.undo_seconds);
    }
    session_call("block.close", (char *)b.p);
    hidden_note_close("", "");
    buffer_free(&b);
}

static s32 command_close(Args *a)
{
    char window_id[96];
    copy_text(window_id, sizeof window_id, app.focused);
    if (closing_windows(&(Closing){.block_id = window_id}, a->bang))
    {
        return -1;
    }
    if (window_id[0] && view_has_block(app.view, window_id)) // (an autocmd can have closed it)
    {
        hidden_close_pane(window_id, a->bang);
    }
    return 0;
}

static s32 command_only(Args *a)
{
    char tab_id[96], stays_id[96];
    copy_text(tab_id, sizeof tab_id, app.active_tab);
    copy_text(stays_id, sizeof stays_id, app.focused);
    if (closing_windows(&(Closing){.tab_id = tab_id, .stays_id = stays_id}, a->bang))
    {
        return -1;
    }
    if (strcmp(app.active_tab, tab_id) || strcmp(app.focused, stays_id))
    { // (the others were told of, not this one)
        fail("an autocmd moved the focus: nothing was closed");
        return -1;
    }
    hidden_close_others();
    return 0;
}

// :buffersend TEXT, its keys in Neovim's notation: ":buffersend make<CR>"
static s32 command_buffersend(Args *a)
{
    if (!app.focused[0])
    {
        return 0;
    }
    if (!a->rest)
    { // the next key goes to the program as it is, as Vim's ctrl-v (a rextty in this one gets its own keys)
        app.send_next_key = true;
        notify(false, "the next key goes to the program");
        return 0;
    }
    return pane_input_send_text(app.session_id, app.focused_buffer, a->rest, strlen(a->rest),
                                (PaneSendOptions){.keys = true});
}

// the font's size: the window's own (in a terminal, the font is the terminal's)
static s32 command_font(Args *a)
{
    s32 step = !strcmp(a->argv[0], "fontincrease") ? 1 : !strcmp(a->argv[0], "fontdecrease") ? -1 : 0;
    if (!frontend_font_step(step))
    {
        fail("the font is your terminal's here (Ghostty: ctrl+= ctrl+- ctrl+0); rextty's window sizes its own");
        return -1;
    }
    return 0;
}

// (<C-l>, as Neovim's, clears what lingers too: the search's highlights, what the mouse selected in the app window, and
// that the focused buffer's agent is done or failed)
static s32 command_redraw(Args *a)
{
    activity_mark_seen(app.focused_buffer);
    normal_search_hide();
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *pane = app.panes[i];
        if (pane->term && !(normal_on_pane(pane) && normal_selecting())) // (v's stays, as in Neovim)
        {
            ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
            pane->dirty = true;
        }
    }
    app_redraw_all();
    return 0;
}

static s32 command_reload(Args *a)
{
    // Not under running Lua: it would close the state that's running. From a Lua
    // function: once it returns. From init.lua itself: never (it would loop).
    if (config_busy() == 2)
    {
        return 0;
    }
    if (config_busy())
    {
        app.reload_pending = true;
        return 0;
    }
    normal_exit();  // (NORMAL mode comes back on the focused pane by itself)
    picker_close(); // (a Lua select or input open: its callback lets go of its refs in the state they're in)
    config_teardown();
    mapping_clear();
    keymap_removals_clear();
    normal_binds_free();
    bufferplugin_forget(); // (the panes' own keys went with the rest: their bufferplugins run again)
    clue_groups_clear();
    options_default();
    config_setup();
    frontend_font_changed();
    if (theme_apply())
    {
        notify_failure(NULL);
    }
    rex_call(&app.rex, "server.config_reload", "{}", NULL); // (Rex's init.lua too; it says when)
    keymap_fetch();
    bufferplugin_update();
    view_relayout();
    app_redraw_all();
    if (!app.message[0] || app.message_level != MESSAGE_ERROR)
    {
        notify(false, app_clean ? "back to the defaults (--clean: init.lua isn't read)" : "reloaded the configuration");
    }
    return 0;
}
