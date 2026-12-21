// Agents that say nothing about themselves (opencode and most others; Claude Code reports with OSC 7501): what they do
// is seen from outside, by looking at their screen now and then. An agent at work keeps its screen moving (a spinner, a
// clock, its answer coming), and one that waits is still. So: moving by itself for two looks, it works; still again, it
// is done, or waits for you if its screen shows a prompt. What is seen is a record like the reported ones, so every
// mark, note and list shows it the same way; a program that reports is never watched.

#define WATCH_RECORD "rextty-watch" // (the record's id; Rex's own come from the program)
// Between looks: uneven, so that a spinner can't be at the same frame at each
#define WATCH_LOOK_MS 700.0
#define WATCH_LOOK_LONG_MS 900.0
#define WATCH_REST_MS 1800.0  // a resting agent whose output doesn't come here (another session's)
#define WATCH_STILL_MS 2400.0 // still for this long, it stopped (a pause in an answer is shorter)
#define WATCH_ASKS_MS 600.0   // a prompt is known by its words: one look that finds it still is enough
#define WATCH_START_MS 3000.0 // a program that starts draws itself: not work
#define WATCH_TOUCH_MS 300.0  // a key's echo can come this long after it
#define WATCH_REPLY_MS 5000.0 // a look without an answer is asked for again
#define WATCH_LINES 16        // a prompt is within the last lines with text

// The agents known by name: as people know it, then the other names it runs under (its file, script or npm package).
// From rex-ox's catalogue, without the names other programs have too.
// clang-format off
static const struct { const char *name, *others; } watch_agents[] = {
    {"aider",        "aider-chat"},
    {"amp",          "@sourcegraph/amp"},
    {"antigravity",  "agy antigravity-cli google-antigravity"},
    {"autohand",     ""},
    {"claude",       "claude-code @anthropic-ai/claude-code"},
    {"cline",        ""},
    {"codebuddy",    "codebuddy-code @tencent-ai/codebuddy-code"},
    {"codex",        "@openai/codex"},
    {"copilot",      "@github/copilot"},
    {"crush",        ""},
    {"cursor-agent", ""},
    {"devin",        ""},
    {"droid",        ""},
    {"gemini",       "gemini-cli @google/gemini-cli"},
    {"goose",        ""},
    {"grok",         "@xai-official/grok"},
    {"hermes",       ""},
    {"junie",        ""},
    {"kilocode",     "@kilocode/cli"},
    {"kimi",         "kimi-code @moonshot-ai/kimi-code"},
    {"kiro-cli",     ""},
    {"mcode",        "@minimax-ai/code"},
    {"omp",          "@oh-my-pi/pi-coding-agent"},
    {"openclaw",     ""},
    {"opencode",     "opencode-ai"},
    {"pi",           "pi-coding-agent"},
    {"qwen",         "qwen-code"},
    {"vibe",         "mistral-vibe"},
    {"vtcode",       ""},
};

// What a prompt's own lines say: both texts are on the screen (NULL: one is enough). Only what a dialog or a prompt
// says, not what an answer might: a waiting mark stays until the prompt goes.
static const struct { const char *text, *also; WatchAsks asks; } watch_prompts[] = {
    {"permission required",     NULL,         WATCH_ASKS_PERMISSION}, // opencode
    {"allow once",              NULL,         WATCH_ASKS_PERMISSION},
    {"allow always",            "reject",     WATCH_ASKS_PERMISSION},
    {"always allow",            "deny",       WATCH_ASKS_PERMISSION},
    {"don't ask again",         "yes",        WATCH_ASKS_PERMISSION},
    {"waiting for user confirmation", NULL,   WATCH_ASKS_PERMISSION},
    {"waiting for approval",    NULL,         WATCH_ASKS_PERMISSION},
    {"do you want to",          "1. yes",     WATCH_ASKS_PERMISSION},
    {"would you like to",       "1. yes",     WATCH_ASKS_PERMISSION},
    {"(y)es/(n)o",              NULL,         WATCH_ASKS_QUESTION}, // aider
    {"(y/n)",                   NULL,         WATCH_ASKS_QUESTION},
    {"[y/n]",                   NULL,         WATCH_ASKS_QUESTION},
    {"type your own answer",    NULL,         WATCH_ASKS_QUESTION}, // opencode
    {"enter to select",         NULL,         WATCH_ASKS_QUESTION},
    {"enter to confirm",        NULL,         WATCH_ASKS_QUESTION},
    {"enter to submit answer",  NULL,         WATCH_ASKS_QUESTION},
};
// clang-format on

// whether name is one of a list's words (spaces or commas between them)
static bool watch_list_has(const char *list, const char *name, u64 size)
{
    while (size && *list)
    {
        list += strspn(list, " ,");
        u64 word = strcspn(list, " ,");
        if (word == size && !strncasecmp(list, name, size))
        {
            return true;
        }
        list += word;
    }
    return false;
}

static bool watch_agent_of(const char *name, u64 size, char *out, u64 out_size)
{
    for (u64 i = 0; i < array_count(watch_agents); i++)
    {
        if (watch_list_has(watch_agents[i].name, name, size) || watch_list_has(watch_agents[i].others, name, size))
        {
            copy_text(out, out_size, watch_agents[i].name);
            return true;
        }
    }
    if (watch_list_has(app.opt.activity_agents, name, size))
    {
        snprintf(out, out_size, "%.*s", (s32)size, name);
        return true;
    }
    return false;
}

static bool watch_agent_name(const Json *process, char *out, u64 size)
{
    if (saved_is_claude(process))
    { // (its file is named by its version)
        copy_text(out, size, "claude");
        return true;
    }
    static const char *const keys[] = {"name", "argv0", "invoked_path", "script"};
    static const char *const endings[] = {".js", ".mjs", ".cjs", ".py", ".exe"};
    for (u64 i = 0; i < array_count(keys); i++)
    { // (most run in node or python: the script says which)
        const char *path = json_get_str(process, keys[i], "");
        const char *slash = strrchr(path, '/');
        const char *file = slash ? slash + 1 : path;
        file += *file == '-'; // (a login shell's)
        u64 length = strlen(file);
        for (u64 j = 0; j < array_count(endings); j++)
        {
            u64 ending = strlen(endings[j]);
            if (length > ending && !strcmp(file + length - ending, endings[j]))
            {
                length -= ending;
                break;
            }
        }
        if (watch_agent_of(file, length, out, size))
        {
            return true;
        }
    }
    // the npm package its script is in: the innermost node_modules' (…/node_modules/@openai/codex/bin/run.js)
    const char *package = NULL, *script = json_get_str(process, "script", "");
    for (const char *at = script; (at = strstr(at, "node_modules/")); package = at)
    {
        at += strlen("node_modules/");
    }
    if (!package)
    {
        return false;
    }
    u64 length = strcspn(package, "/");
    if (*package == '@' && package[length])
    {
        length += 1 + strcspn(package + length + 1, "/");
    }
    return watch_agent_of(package, length, out, size);
}

// what the screen asks, from Rex's vt format of it: its last lines, without the escape sequences between the words
static WatchAsks watch_screen_asks(const char *vt)
{
    ArenaTemp scratch = scratch_begin(NULL);
    char *text = arena_push_array(scratch.arena, char, strlen(vt) + 1);
    u64 size = 0;
    for (const char *c = vt; *c;)
    {
        if (*c != 0x1b)
        {
            text[size++] = *c++;
            continue;
        }
        c++;
        if (*c == '[')
        { // CSI: up to its final byte
            for (c++; *c && !(*c >= 0x40 && *c <= 0x7e); c++)
            {
            }
            c += *c != 0;
        }
        else if (*c == ']' || *c == 'P' || *c == '_')
        { // a string (OSC, DCS, APC): up to BEL or ST
            for (c++; *c && *c != 0x07 && *c != 0x1b; c++)
            {
            }
            c += *c == 0x07 ? 1 : *c && c[1] == '\\' ? 2 : 0;
        }
        else
        {
            c += *c != 0;
        }
    }
    s32 lines = 0;
    u64 from = size;
    bool has_text = false;
    while (from > 0 && lines < WATCH_LINES)
    {
        from--;
        lines += text[from] == '\n' && has_text;
        has_text = text[from] == '\n' ? false : has_text || !isspace((u8)text[from]);
    }
    WatchAsks asks = WATCH_ASKS_NOTHING;
    for (u64 i = 0; i < array_count(watch_prompts) && !asks; i++)
    {
        if (strcasestr(text + from, watch_prompts[i].text) &&
            (!watch_prompts[i].also || strcasestr(text + from, watch_prompts[i].also)))
        {
            asks = watch_prompts[i].asks;
        }
    }
    scratch_end(scratch);
    return asks;
}

static s32 watch_record(const Activity *a)
{
    for (s32 i = 0; i < a->record_count; i++)
    {
        if (!strcmp(a->rec[i].id, WATCH_RECORD))
        {
            return i;
        }
    }
    return -1;
}

// a program that reports speaks for itself
static bool watch_is_due_to(const Activity *a)
{
    return a->agent[0] && (!a->record_count || watch_record(a) >= 0);
}

static void watch_forget(Activity *a)
{
    s32 i = watch_record(a);
    if (i >= 0)
    {
        a->rec[i] = a->rec[--a->record_count];
    }
    a->watch = (Watch){0};
}

// What was seen, as the program would have said it. tell: with its note and notification (a can be elsewhere after:
// activity_state_moved)
static void watch_set(Activity *a, s32 state, bool tell)
{
    s32 before = a->state, i = watch_record(a);
    if (i < 0)
    {
        i = a->record_count++; // (the only one: watch_is_due_to)
    }
    ActivityRecord *rec = &a->rec[i];
    *rec = (ActivityRecord){.state = state};
    copy_text(rec->id, sizeof rec->id, WATCH_RECORD);
    copy_text(rec->app, sizeof rec->app, a->agent);
    if (state == ACT_BLOCKED && (a->watch.screen_asks || a->watch.title_asks))
    {
        bool permission = a->watch.screen_asks == WATCH_ASKS_PERMISSION;
        copy_text(rec->kind, sizeof rec->kind, permission ? "permission" : a->watch.screen_asks ? "question" : "");
    }
    LOG("watch: %s in %s: %s", a->agent, a->block_id, activity_state_name(state));
    activity_state_moved(a, before, tell);
}

// One look: the screen changed since the last one, or not
static void watch_look(Activity *a, bool changed)
{
    Watch *w = &a->watch;
    f64 now = time_now_ms(), since = w->looked_at - WATCH_TOUCH_MS;
    bool by_itself =
        !(w->touched_at && w->touched_at >= since) && !(w->started_at && now < w->started_at + WATCH_START_MS);
    bool asks = w->screen_asks || w->title_asks;
    w->looked_at = now;
    if (changed)
    {
        w->moved_at = now;
        w->moving = by_itself ? w->moving + 1 : 0;
        w->unsettled |= by_itself;
    }
    else if (a->state != ACT_WORKING)
    {
        w->moving = 0; // (one change now and then, such as a clock's minute, is not work)
    }
    if (a->state == ACT_BLOCKED && !asks)
    { // (answered: it goes on)
        w->unsettled = true;
        watch_set(a, ACT_WORKING, true);
        return;
    }
    f64 still_ms = asks ? WATCH_ASKS_MS : WATCH_STILL_MS;
    if (w->title_asks || ((w->unsettled || a->state == ACT_WORKING) && now >= w->moved_at + still_ms))
    {
        w->unsettled = false, w->moving = 0;
        if (asks && a->state != ACT_BLOCKED)
        {
            watch_set(a, ACT_BLOCKED, true);
        }
        else if (!asks && a->state == ACT_WORKING)
        {
            watch_set(a, ACT_DONE, true);
        }
        return;
    }
    if (w->moving >= 2 && a->state != ACT_WORKING && a->state != ACT_BLOCKED)
    {
        watch_set(a, ACT_WORKING, true);
    }
}

static void watch_on_screen(void *context, const Json *payload, const Json *error)
{
    Activity *a = activity_find(context, false);
    if (!a || !a->watch.asked_at)
    {
        return; // (closed, or another program since)
    }
    Watch *w = &a->watch;
    w->asked_at = 0;
    const char *screen = json_get_str(payload, "content", NULL);
    if (error || !screen || !watch_is_due_to(a))
    {
        return;
    }
    u64 hash = 14695981039346656037u; // (FNV-1a)
    for (const char *c = screen; *c; c++)
    {
        hash = (hash ^ (u8)*c) * 1099511628211u;
    }
    bool first = !w->has_screen, changed = !first && hash != w->screen_hash;
    if (first || changed)
    {
        w->screen_asks = watch_screen_asks(screen);
    }
    w->screen_hash = hash, w->has_screen = true;
    if (first)
    {
        w->looked_at = w->moved_at = time_now_ms();
        if (w->screen_asks && !w->started_at)
        { // (it waited before rextty attached: its mark, without a note)
            watch_set(a, ACT_BLOCKED, false);
        }
        return;
    }
    watch_look(a, changed);
}

// the pane whose output comes here (NULL: it doesn't, so whether the screen changed is only known by looking)
static const Pane *watch_pane(const char *block_id)
{
    for (s32 i = 0; i < pane_count_streams(); i++)
    {
        const Pane *p = pane_stream_at(i);
        if (p->state == PANE_LIVE && !strcmp(p->block_id, block_id))
        {
            return p;
        }
    }
    return NULL;
}

static void watch_tick(f64 now, f64 *wake)
{
    for (s32 i = 0; i < app.activity_count; i++)
    {
        Activity *a = &app.activities[i];
        Watch *w = &a->watch;
        if (!watch_is_due_to(a) || app.reconnecting || app.stopping)
        {
            continue;
        }
        if (w->asked_at && now < w->asked_at + WATCH_REPLY_MS)
        {
            *wake = MIN(*wake, w->asked_at + WATCH_REPLY_MS);
            continue;
        }
        const Pane *p = watch_pane(a->block_id);
        bool same = p && w->has_screen && p->output_count == w->output_count;
        bool rests = !w->unsettled && a->state != ACT_WORKING;
        if (same && rests && !(w->title_asks && a->state != ACT_BLOCKED))
        {
            continue; // (nothing to see until it writes: no wake for it)
        }
        if (now < w->look_at)
        {
            *wake = MIN(*wake, w->look_at);
            continue;
        }
        w->look_at = now + (rests && !p ? WATCH_REST_MS : w->looks++ % 2 ? WATCH_LOOK_LONG_MS : WATCH_LOOK_MS);
        *wake = MIN(*wake, w->look_at);
        if (same)
        {
            watch_look(a, false);
            continue;
        }
        w->output_count = p ? p->output_count : 0;
        w->asked_at = now;
        Buffer request = {0};
        pane_block_method_payload(&request, a->session_id, a->block_id, "format",
                                  "{\"format\":\"vt\",\"area\":{\"from\":{\"tag\":\"active\",\"x\":0,\"y\":0}}}");
        rex_call_with(&app.rex, "block.method", (char *)request.p, watch_on_screen, NULL, a->block_id,
                      strlen(a->block_id) + 1);
        clear_error(); // (a lost connection is told elsewhere)
        buffer_free(&request);
    }
}

static void watch_on_process(Activity *a, const Json *payload)
{
    char agent[sizeof a->agent] = "";
    bool found = watch_agent_name(json_get(payload, "foreground"), agent, sizeof agent);
    const Json *ancestors = json_get(payload, "ancestors");
    for (const Json *process = ancestors ? ancestors->child : NULL; process && !found; process = process->next)
    { // (a command or an editor it started is in front)
        found = watch_agent_name(process, agent, sizeof agent);
    }
    if (!strcmp(agent, a->agent))
    {
        return;
    }
    s32 before = a->state;
    watch_forget(a);
    copy_text(a->agent, sizeof a->agent, agent);
    a->watch.started_at = time_now_ms();
    activity_fold(a);
    if (a->state != before)
    { // (what was seen of it ended with it)
        a->unseen = false;
        activity_marks_changed();
    }
}

static void watch_on_title(Activity *a, const char *title)
{
    a->watch.title_asks = strcasestr(title, "action required") != NULL; // (Gemini CLI's and Codex's)
}

static void watch_on_touched(const char *block_id)
{
    Activity *a = activity_find(block_id, false);
    if (a)
    {
        a->watch.touched_at = time_now_ms();
    }
}
