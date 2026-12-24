// Program Resume: what Rex would start again in this terminal after a restart, and why not.

// Rex's reasons for not trusting a record, in words (its schema lists them)
static const char *resume_reason(const char *code)
{
    static const struct
    {
        const char *code, *words;
    } reasons[] = {
        {"no_rule", "no rule for it in Rex's init.lua"},
        {"wrapped", "it runs under another program (bwrap…)"},
        {"program_differs", "the process isn't the program the command starts"},
        {"program_not_found", "its program isn't in its PATH"},
        {"program_in_dir", "its program is only found in the folder it starts in"},
        {"flag_not_listed", "started with a flag the rule doesn't list"},
        {"flag_value", "a flag's value doesn't fit the rule"},
        {"word_excepted", "a subcommand the rule excepts (not interactive)"},
        {"flags_differ", "the command goes on past what the rule allows"},
        {"extra_argument", "an argument the rule doesn't name"},
        {"dir_not_allowed", "it would start outside the rule's folders"},
        {"launch_unreadable", "Rex couldn't read its command line"},
        {"config_incomplete", "Rex's init.lua failed to load: nothing is trusted"},
    };
    for (u64 i = 0; i < array_count(reasons); i++)
    {
        if (!strcmp(reasons[i].code, code))
        {
            return reasons[i].words;
        }
    }
    return code; // (a newer one: as Rex says it)
}

static void resume_on_reply(void *context, const Json *payload, const Json *error)
{
    if (error)
    {
        notify(true, "program resume: %s", json_get_str(error, "message", "?"));
        return;
    }
    const Json *recs = json_get(payload, "records");
    s32 n = json_len(recs);
    if (n <= 0)
    { // (nothing to list: a message, not a picker of sentences)
        notify(false,
               "Nothing here comes back after a server restart. Programs report themselves, or a rule in "
               "Rex's init.lua finds them: rex.set(\"resume.trust.nvim\", { command = { \"nvim\" }, detect = true })");
        app.message_until = time_now_ms() + 8000; // (long: time to read it)
        return;
    }
    // first each row's words, then the columns as wide as what's in them
    ArenaTemp scratch = scratch_begin(NULL);
    struct Row
    {
        const char *program;
        char status[160], cwd[400];
        bool chosen;
    } *row = arena_push_array(scratch.arena, struct Row, n);
    const char *home = getenv("HOME");
    u64 hl = home ? strlen(home) : 0;
    s32 wp = 4, ws = 4, k = 0;
    for (const Json *r = recs->child; r && k < n; r = r->next, k++)
    {
        struct Row *w = &row[k];
        w->program = json_get_str(r, "program", "?");
        w->chosen = json_get_bool(r, "chosen", false);
        if (w->chosen)
        {
            snprintf(w->status, sizeof w->status, "comes back");
        }
        else if (json_get_bool(r, "trusted", false))
        {
            snprintf(w->status, sizeof w->status, "could come back");
        }
        else
        {
            const char *why = json_get_str(r, "untrusted_reason", "");
            snprintf(w->status, sizeof w->status, "won't: %s", resume_reason(*why ? why : "no_rule"));
        }
        const char *cwd = json_get_str(r, "cwd", "");
        if (hl > 1 && !strncmp(cwd, home, hl) && (cwd[hl] == '/' || !cwd[hl]))
        {
            snprintf(w->cwd, sizeof w->cwd, "~%s", cwd + hl);
        }
        else
        {
            snprintf(w->cwd, sizeof w->cwd, "%s", cwd);
        }
        wp = MAX(wp, screen_text_columns(w->program)), ws = MAX(ws, screen_text_columns(w->status));
    }
    wp = MIN(wp, 20), ws = MIN(ws, MAX(30, app.scr.cols * 55 / 100));
    Buffer b = {0};
    for (s32 i = 0; i < k; i++)
    {
        buffer_append_text(&b, row[i].chosen ? "▶ " : "  ");
        draw_text_cell(&b, row[i].program, wp);
        buffer_append_text(&b, "  ");
        draw_text_cell(&b, row[i].status, ws);
        buffer_append_text(&b, "  ");
        buffer_append_text(&b, row[i].cwd);
        buffer_append_byte(&b, '\n');
    }
    scratch_end(scratch);
    PickerOptions o = {
        .prompt = "program resume ", .note = "▶ is what comes back after a server restart", .keep_order = true};
    ui_pick_text((char *)b.p, b.len, &o, NULL, NULL, 0);
    buffer_free(&b);
}

static s32 command_resumes(Args *a)
{
    if (!app.focused[0])
    {
        return 0;
    }
    pane_block_method_with(app.focused_buffer, "program_resume_records", "{}", resume_on_reply, NULL, 0);
    return 0;
}
