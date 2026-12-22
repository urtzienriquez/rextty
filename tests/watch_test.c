// Agents that report nothing (session/watch.c): which programs are agents, what a screen asks, and the state seen from
// how it moves.

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect(bool ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL %s\n", what);
        failures++;
    }
}

static void expect_agent(const char *process, const char *want)
{
    Json *json = json_parse(process, strlen(process));
    char name[32] = "";
    watch_agent_name(json, name, sizeof name);
    if (strcmp(name, want) != 0)
    {
        printf("FAIL %s: \"%s\", not \"%s\"\n", process, name, want);
        failures++;
    }
    json_free(json);
}

// a look at the agent's screen, ms after the last one
static Activity *look(f64 ms, bool changed)
{
    Activity *a = activity_find("block:agent", false);
    f64 now = time_now_ms();
    f64 *times[] = {&a->watch.looked_at, &a->watch.moved_at, &a->watch.touched_at, &a->watch.started_at};
    for (u64 i = 0; i < array_count(times); i++)
    { // (time passes: what was, was longer ago)
        *times[i] -= *times[i] ? ms : 0;
    }
    a->watch.looked_at = a->watch.looked_at ? a->watch.looked_at : now - ms;
    watch_look(a, changed);
    return activity_find("block:agent", false);
}

s32 main(void)
{
    options_default();
    app.opt.notify_desktop = false;
    copy_text(app.session_id, sizeof app.session_id, "session:here");
    copy_text(app.focused, sizeof app.focused, "block:other");
    copy_text(app.focused_buffer, sizeof app.focused_buffer, "block:other");

    expect_agent("{\"name\":\"opencode\"}", "opencode");
    expect_agent("{\"name\":\"node\",\"script\":\"/usr/lib/node_modules/@openai/codex/bin/run.js\"}", "codex");
    expect_agent("{\"name\":\"node\",\"argv0\":\"node\",\"script\":\"/home/u/.npm/bin/gemini\"}", "gemini");
    expect_agent("{\"name\":\"python3\",\"script\":\"/home/u/.local/bin/aider\"}", "aider");
    expect_agent("{\"name\":\"node\",\"script\":\"/home/u/proj/node_modules/vite/bin/vite.js\"}", "");
    expect_agent("{\"name\":\"nvim\"}", "");
    expect_agent("{\"name\":\"bash\",\"argv0\":\"-bash\"}", "");
    expect_agent("{\"name\":\"\"}", "");
    expect_agent("{\"name\":\"myagent\"}", "");
    copy_text(app.opt.activity_agents, sizeof app.opt.activity_agents, "other, myagent");
    expect_agent("{\"name\":\"myagent\"}", "myagent");

    expect(watch_screen_asks("\x1b[1mPermission\x1b[0m\x1b[33m required\x1b[0m\r\n $ ls\r\n\r\n\r\n") ==
               WATCH_ASKS_PERMISSION,
           "a prompt is read through its colours");
    expect(watch_screen_asks("Run it? (y/n) ") == WATCH_ASKS_QUESTION, "a question");
    expect(!watch_screen_asks("I can do that. Would you like me to go on?\r\n> "), "an answer isn't a prompt");
    expect(!watch_screen_asks("Do you want to\r\nknow more"), "half a dialog isn't one");
    Buffer old = {0};
    buffer_append_text(&old, "Permission required\r\n");
    for (s32 i = 0; i < 40; i++)
    {
        buffer_append_text(&old, "text\r\n");
    }
    buffer_append_byte(&old, 0);
    expect(!watch_screen_asks((char *)old.p), "a prompt far up is past");
    buffer_free(&old);
    expect(!watch_screen_asks("\x1b[") && !watch_screen_asks("\x1b]0;x") && !watch_screen_asks("\x1b"),
           "cut sequences");

    const char *front = "{\"foreground\":{\"name\":\"opencode\"}}";
    Json *process = json_parse(front, strlen(front));
    activity_event("session:here", "block:agent", "process_changed", process);
    Activity *a = activity_find("block:agent", false);
    expect(!strcmp(a->agent, "opencode"), "the program in front is an agent");
    a = look(800, true), a = look(800, true);
    expect(a->state == ACT_IDLE, "drawing itself at the start isn't work");
    a = look(4000, false);
    a = look(800, true);
    expect(a->state == ACT_IDLE, "one change isn't work");
    a = look(800, true);
    expect(a->state == ACT_WORKING, "a screen that keeps moving is work");
    a = look(800, false);
    expect(a->state == ACT_WORKING, "a short pause is still work");
    a = look(2500, false);
    expect(a->state == ACT_DONE && a->unseen, "still again, it is done, out of sight");
    for (s32 i = 0; i < 6; i++)
    {
        watch_on_touched("block:agent");
        a = look(100, true);
    }
    expect(a->state == ACT_DONE, "typing isn't work");
    a = look(3000, true), a = look(800, true), a = look(800, true);
    expect(a->state == ACT_WORKING, "it works again");
    a->watch.screen_asks = WATCH_ASKS_PERMISSION;
    a = look(800, true), a = look(2500, false);
    expect(a->state == ACT_BLOCKED && !strcmp(a->rec[0].kind, "permission"),
           "a prompt on a still screen waits for you");
    a = look(5000, false);
    expect(a->state == ACT_BLOCKED, "until it is answered");
    a->watch.screen_asks = WATCH_ASKS_NOTHING;
    watch_on_touched("block:agent");
    a = look(500, true);
    expect(a->state == ACT_WORKING, "answered, it goes on");
    a = look(2500, false);
    expect(a->state == ACT_DONE, "and ends");

    // what is out of sight is told: a pane of another tab is kept too, but isn't seen
    Pane *hidden = pane_new("block:agent", "block:agent"), *panes[1] = {hidden};
    app.panes = panes, app.pane_count = 1;
    hidden->in_other_tab = true;
    expect(!view_block_visible("block:agent"), "a pane in another tab is out of sight");
    a = look(4000, true), a = look(800, true), a = look(2500, false);
    expect(a->state == ACT_DONE && a->attention && strstr(app.message, "opencode"), "its end is told");
    hidden->in_other_tab = false, hidden->w = 40, hidden->h = 5;
    expect(view_block_visible("block:agent"), "a pane of the tab shown is in sight");
    app.panes = NULL, app.pane_count = 0;
    pane_free(hidden);

    // a program that reports is believed; what was seen goes
    const char *report = "{\"id\":\"\",\"record\":{\"state\":\"working\",\"app\":\"opencode\"}}";
    Json *status = json_parse(report, strlen(report));
    activity_event("session:here", "block:agent", "program_status_changed", status);
    a = activity_find("block:agent", false);
    expect(a->state == ACT_WORKING && a->record_count == 1 && !watch_is_due_to(a), "a report replaces what was seen");
    const char *gone = "{\"ids\":[\"\"]}";
    Json *removed = json_parse(gone, strlen(gone));
    activity_event("session:here", "block:agent", "program_status_removed", removed);
    a = activity_find("block:agent", false);
    a = look(4000, true), a = look(800, true);
    expect(a->state == ACT_WORKING && watch_is_due_to(a), "watched again once it reports no more");
    const char *shell = "{\"foreground\":{\"name\":\"bash\"}}";
    Json *back = json_parse(shell, strlen(shell));
    activity_event("session:here", "block:agent", "process_changed", back);
    a = activity_find("block:agent", false);
    expect(a->state == ACT_IDLE && !a->agent[0] && !a->record_count, "it goes with its program");
    json_free(process), json_free(status), json_free(removed), json_free(back);
    if (!failures)
    {
        printf("watch: all passed\n");
    }
    return failures != 0;
}
