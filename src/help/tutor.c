// The tutor (:tutor): lessons (doc/tutor.txt, compiled in) in a session of their own, read in a reader pane beside a
// shell to practise in. Each exercise is a mark in the text, {x:NAME}, shown ✗ until rextty sees it done: an event
// (tutor_note) from what ran, a command's name, "n:" and a NORMAL command's, or rextty's own ("yanked").

#define TUTOR_SESSION "tutor"

typedef struct
{
    const char *name; // its mark in the text: {x:name}
    s32 lesson;
    const char *events; // any of these, separated by spaces, does it
    bool in_tutor;      // only in the tutor's session
    const char *done;   // the message when it is done
} TutorExercise;

// in each lesson's order: an exercise is looked at once the ones before it in its lesson are done
// clang-format off
static const TutorExercise tutor_exercises[] = {
    {"terminal",   1, "n:terminal n:insert n:append n:insert-start n:append-end", false, "TERMINAL mode"},
    {"normal",     1, "mode",                                     false, "back to NORMAL mode"},
    {"once",       1, "normal-once",                              false, "one NORMAL command"},
    {"top",        2, "n:top",                                    false, "the top"},
    {"bottom",     2, "n:bottom",                                 false, "the bottom"},
    {"search",     2, "n:search n:search-backward",               false, "a search"},
    {"next",       2, "n:search-next n:search-previous",          false, "the next match"},
    {"visual",     2, "n:visual n:visual-line n:visual-block",    false, "a selection"},
    {"yank",       2, "yanked",                                   false, "yanked"},
    {"split",      3, "panesplit",                                false, "a split"},
    {"focus",      3, "panefocus panenavigate",                   false, "another pane"},
    {"zoom",       3, "panezoom",                                 false, "zoomed"},
    {"unzoom",     3, "panezoom",                                 false, "back from the zoom"},
    {"resize",     3, "paneresize",                               false, "a border moved"},
    {"close",      3, "paneclose",                                false, "a pane closed"},
    {"float",      4, "floatnew",                                 false, "a float"},
    {"minimize",   4, "floatminimize",                            false, "minimized"},
    {"floats",     4, "floats",                                   false, "the floats"},
    {"tabnew",     5, "tabnew",                                   false, "a tab"},
    {"tabrename",  5, "tabrename",                                false, "a tab renamed"},
    {"tabnext",    5, "tabnext tabprevious",                      false, "another tab"},
    {"tabclose",   5, "tabclose",                                 false, "a tab closed"},
    {"echo",       6, "echo",                                     false, "a message"},
    {"commands",   6, "commands",                                 false, "the commands"},
    {"keys",       6, "keys",                                     false, "the keys"},
    {"again",      6, "echo",                                     false, "run again"},
    {"sessions",   7, "sessions",                                 false, "the sessions"},
    {"sessionnew", 7, "sessionnew",                               false, "a session"},
    {"back",       7, "session_changed",                          true,  "back in the tutor"},
    {"undo",       7, "undo",                                     false, "undone"},
    {"help",       8, "help",                                     false, "the help"},
    {"link",       8, "help-link",                                false, "a link followed"},
    {"helpback",   8, "help-back",                                false, "back"},
    {"K",          8, "n:help",                                   false, "K"},
    {"option",     9, "lua",                                      false, "an option set"},
    {"map",        9, "lua",                                      false, "a key mapped"},
    {"reload",     9, "reload",                                   false, "init.lua read again"},
};
// clang-format on

// the lessons, by number from 1: what :tutor completes
static const char *const tutor_lessons[] = {"modes",   "reading",  "panes", "floats", "tabs",
                                            "cmdline", "sessions", "help",  "config"};

static struct
{
    bool started; // :tutor ran: events count from now
    bool done[array_count(tutor_exercises)];
    HelpReader reader;
    char path[1024]; // the lessons as shown, in the data folder (written again when a mark changes)
} tutor_state;

static bool tutor_pane_is(const Pane *p)
{
    return help_reader_is(&tutor_state.reader, p);
}

static HelpReader *tutor_reader(void)
{
    return &tutor_state.reader;
}

// the lessons with their marks: ✗, or ✓ for what is done; ansi: as the pane shows them
static void tutor_text(Buffer *out, bool ansi)
{
    ArenaTemp scratch = scratch_begin(out->arena);
    Buffer marked = {.arena = scratch.arena};
    for (const char *s = help_tutor_text; *s;)
    {
        const char *mark = strstr(s, "{x:");
        const char *end = mark ? strchr(mark, '}') : NULL;
        if (!end)
        {
            buffer_append_text(&marked, s);
            break;
        }
        buffer_append(&marked, s, (u64)(mark - s));
        bool done = false;
        for (u64 i = 0; i < array_count(tutor_exercises); i++)
        {
            const char *name = tutor_exercises[i].name;
            if (strlen(name) == (u64)(end - mark - 3) && !strncmp(mark + 3, name, strlen(name)))
            {
                done = tutor_state.done[i];
            }
        }
        if (ansi)
        {
            buffer_append_text(&marked, done ? "\x1b[32m✓\x1b[0m" : "\x1b[31m✗\x1b[0m");
        }
        else
        {
            buffer_append_text(&marked, done ? "✓" : "✗");
        }
        s = end + 1;
    }
    buffer_append_byte(&marked, 0);
    help_render_page(out, (const char *)marked.p, ansi);
    scratch_end(scratch);
}

// the lessons written to the data folder (when they changed): their path; NULL: fail()
static const char *tutor_file(void)
{
    Buffer text = {0};
    tutor_text(&text, true);
    bool ok = data_file_write("tutor.txt", (const char *)text.p, text.len, tutor_state.path, sizeof tutor_state.path);
    buffer_free(&text);
    if (!ok)
    {
        fail("tutor: can't write the lessons in rextty's data folder");
        return NULL;
    }
    return tutor_state.path;
}

// the lesson for a word: its number or its name (none: the first); 0 if there's no such lesson
static s32 tutor_lesson_find(const char *word)
{
    if (!word || !*word)
    {
        return 1;
    }
    for (s32 i = 0; i < (s32)array_count(tutor_lessons); i++)
    {
        if (!strcasecmp(word, tutor_lessons[i]) || atoi(word) == i + 1)
        {
            return i + 1;
        }
    }
    return 0;
}

static bool tutor_lesson_is_done(s32 lesson)
{
    for (u64 i = 0; i < array_count(tutor_exercises); i++)
    {
        if (tutor_exercises[i].lesson == lesson && !tutor_state.done[i])
        {
            return false;
        }
    }
    return true;
}

// The tutor's pane shows the lessons again, as they are now, where it was.
static void tutor_redraw(void)
{
    const char *path = tutor_file();
    HelpReader *reader = &tutor_state.reader;
    Pane *p = path ? help_reader_pane(reader, TUTOR_LABEL, path) : NULL;
    if (!p)
    {
        clear_error();
        return;
    }
    if (!reader->pending[0] && !reader->place_pending)
    {
        reader->pending_place = help_reader_place(reader, p);
        reader->place_pending = true;
    }
    help_reader_send(reader, p, path);
}

// Something happened (the file's comment says what an event is): the next exercise of each lesson that it does is
// done.
static void tutor_note(const char *event)
{
    if (!tutor_state.started)
    {
        return;
    }
    u64 size = strlen(event);
    s32 done_now = -1;
    for (s32 lesson = 1; lesson <= (s32)array_count(tutor_lessons); lesson++)
    {
        for (u64 i = 0; i < array_count(tutor_exercises); i++)
        {
            const TutorExercise *e = &tutor_exercises[i];
            if (e->lesson != lesson || tutor_state.done[i])
            {
                continue;
            }
            // (the first exercise not done yet: it, or nothing in this lesson)
            bool matches = false;
            for (const char *s = e->events; *s && !matches;)
            {
                const char *space = strchr(s, ' ');
                u64 word = space ? (u64)(space - s) : strlen(s);
                matches = word == size && !strncmp(s, event, size);
                s += word + (space != NULL);
            }
            if (matches && (!e->in_tutor || !strcmp(app.session_label, TUTOR_SESSION)))
            {
                tutor_state.done[i] = true;
                done_now = (s32)i;
            }
            break;
        }
    }
    if (done_now < 0)
    {
        return;
    }
    const TutorExercise *e = &tutor_exercises[done_now];
    if (tutor_lesson_is_done(e->lesson))
    {
        notify(false, "✓ %s: lesson %d is done%s", e->done, e->lesson,
               e->lesson < (s32)array_count(tutor_lessons) ? " (:tutor next goes on)" : ", and the tutor too");
    }
    else
    {
        notify(false, "✓ %s", e->done);
    }
    tutor_redraw();
}

// a NORMAL command ran (modes/normal_run.c)
static void tutor_note_normal(const char *name)
{
    if (tutor_state.started)
    {
        char event[64];
        snprintf(event, sizeof event, "n:%s", name);
        tutor_note(event);
    }
}

// the view changed (client/view.c): the tutor's pane, once it is in the view, is given the lessons
static void tutor_on_view(void)
{
    if (tutor_state.started && !help_pane_find(tutor_state.reader.block_id) && tutor_state.path[0])
    {
        help_reader_pane(&tutor_state.reader, TUTOR_LABEL, tutor_state.path);
    }
}

// the first lesson not done yet (past the last: the last)
static s32 tutor_next_lesson(void)
{
    for (s32 lesson = 1; lesson <= (s32)array_count(tutor_lessons); lesson++)
    {
        if (!tutor_lesson_is_done(lesson))
        {
            return lesson;
        }
    }
    return (s32)array_count(tutor_lessons);
}

// :tutor [LESSON]: the tutor's session (made if it isn't there), at a lesson (a number, a name, or "next")
static s32 command_tutor(Args *a)
{
    const char *word = a->rest;
    s32 lesson = word && !strcmp(word, "next") ? tutor_next_lesson() : tutor_lesson_find(word);
    if (!lesson)
    {
        fail("tutor: a lesson from 1 to %d, or its name (modes, reading, panes...)", (s32)array_count(tutor_lessons));
        return -1;
    }
    if (servers_refuse_remote())
    { // (the lessons are a file of this machine)
        return -1;
    }
    tutor_state.started = true;
    const char *path = tutor_file();
    if (!path)
    {
        return -1;
    }
    HelpReader *reader = &tutor_state.reader;
    snprintf(reader->pending, sizeof reader->pending, "tutor-%d", lesson);
    reader->place_pending = false;
    char id[96];
    if (!session_find_id(TUTOR_SESSION, id, sizeof id))
    {
        if (strcmp(id, app.session_id) != 0)
        {
            reader->block_id[0] = 0; // (found again in its view)
            return session_switch(id);
        }
        Pane *p = help_reader_pane(reader, TUTOR_LABEL, path);
        if (!p && reader->opening)
        {
            return 0; // (another run's pane, being replaced: the new one shows the lesson)
        }
        if (!p)
        {
            fail("tutor: the session has no tutor pane (:sessionclose tutor, then :tutor, makes a new one)");
            return -1;
        }
        help_focus(p);
        help_reader_try_jump(reader);
        return 0;
    }
    // a session of its own: the lessons at the left, a shell at the right
    clear_error();
    Buffer b = {0};
    f64 ratio = app.cols > 0 ? MIN(MAX(80.0 / app.cols, 0.5), 0.75) : 0.55; // (the lessons are 78 columns wide)
    buffer_printf(&b,
                  "{\"label\":\"" TUTOR_SESSION "\",\"initial_windows\":[{\"window_label\":\"tutor\","
                  "\"layout\":{\"split\":{\"direction\":\"horizontal\",\"ratio\":%.3f,\"before\":{\"block\":",
                  ratio);
    help_reader_command(&b, help_reader_next(reader), path, TUTOR_LABEL);
    buffer_append_text(&b, "},\"after\":{\"block\":");
    shell_block(&b, NULL, NULL);
    buffer_append_text(&b, "}}}}]}");
    Json *r = rex_call_sync(&app.rex, "session.create", (char *)b.p, 10000);
    buffer_free(&b);
    if (!r)
    {
        prefix_error("tutor: ");
        return -1;
    }
    copy_text(id, sizeof id, json_get_str(r, "session_id", ""));
    const Json *made = json_get(r, "initial_windows");
    const Json *ids = made && made->child ? json_get(made->child, "block_ids") : NULL;
    copy_text(reader->block_id, sizeof reader->block_id,
              ids && ids->child && ids->child->type == J_STR ? ids->child->s : "");
    copy_text(reader->made_block_id, sizeof reader->made_block_id, reader->block_id);
    json_free(r);
    return id[0] ? session_switch(id) : -1;
}

// :tutor's completion: the lessons
static void tutor_complete(void)
{
    for (s32 i = 0; i < (s32)array_count(tutor_lessons); i++)
    {
        char number[16];
        snprintf(number, sizeof number, "%d", i + 1);
        picker_complete_add(tutor_lessons[i], number);
    }
    picker_complete_add("next", "the first lesson not done");
}
