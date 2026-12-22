// The focus moves here before Rex answers (view_focus): views from before don't take it back, Rex's word and other
// clients' do once every request is answered, and a request that failed shows Rex's focus again.

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect(const char *what, const char *tab, const char *block)
{
    if (strcmp(app.active_tab, tab) || strcmp(app.focused, block))
    {
        printf("FAIL %s: focus on %s in %s (want %s in %s)\n", what, app.focused, app.active_tab, block, tab);
        failures++;
    }
}

static void expect_true(bool ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL %s\n", what);
        failures++;
    }
}

// tab "one" with pane a on the left, and b over c on the right; tab "two" with pane d
static void apply(s64 revision, const char *tab, const char *block, bool with_float)
{
    char text[2048];
    snprintf(text, sizeof text,
             "{\"revision\":%" PRId64 ",\"label\":\"test\",\"active_window_id\":\"%s\",\"windows\":["
             "{\"window_id\":\"one\",\"focused_block_id\":\"%s\",\"layers\":[{\"kind\":\"tiled\",\"layout\":"
             "{\"split\":{\"direction\":\"horizontal\",\"ratio\":0.5,\"before\":{\"block_id\":\"a\"},\"after\":"
             "{\"split\":{\"direction\":\"vertical\",\"ratio\":0.5,\"before\":{\"block_id\":\"b\"},"
             "\"after\":{\"block_id\":\"c\"}}}}},"
             "\"blocks\":[{\"block_id\":\"a\"},{\"block_id\":\"b\"},{\"block_id\":\"c\"}]}%s]},"
             "{\"window_id\":\"two\",\"focused_block_id\":\"d\",\"layers\":[{\"kind\":\"tiled\",\"layout\":"
             "{\"block_id\":\"d\"},\"blocks\":[{\"block_id\":\"d\"}]}]}]}",
             revision, tab, strcmp(block, "d") ? block : "a",
             with_float ? ",{\"kind\":\"floating\",\"layer_id\":\"f\",\"layout\":{\"block_id\":\"e\"},"
                          "\"blocks\":[{\"block_id\":\"e\"}]}"
                        : "");
    Json *view = json_parse(text, strlen(text));
    if (!view)
    {
        printf("FAIL the test's view isn't JSON\n");
        exit(1);
    }
    view_apply(view);
}

static void answer(s64 revision)
{
    char text[64];
    snprintf(text, sizeof text, "{\"revision\":%" PRId64 "}", revision);
    Json *payload = json_parse(text, strlen(text));
    view_on_focused(&app.focus_run, payload, NULL);
    json_free(payload);
}

static void answer_error(void)
{
    const char *text = "{\"message\":\"no such pane\"}";
    Json *error = json_parse(text, strlen(text));
    view_on_focused(&app.focus_run, NULL, error);
    json_free(error);
}

// the panes of the view shown get terminals, as if their streams had come
static void make_live(void)
{
    for (s32 i = 0; i < app.pane_count; i++)
    {
        Pane *p = app.panes[i];
        if (!p->term)
        {
            ghostty_terminal_new(NULL, &p->term, 40, 5);
        }
        p->state = PANE_LIVE, p->ticket_pending = false;
    }
}

// as session_switch, without Rex
static void switch_to(const char *id, const char *tab, const char *block, bool keep)
{
    session_swap_panes(id, keep);
    session_forget_view();
    copy_text(app.session_id, sizeof app.session_id, id);
    for (s32 i = 0; i < app.pane_count; i++)
    {
        session_restore_pane(app.panes[i]);
    }
    apply(1, tab, block, false);
}

// the session left keeps its terminals until a third one is shown (or it ended)
static void test_kept_session(void)
{
    view_focus_forget();
    apply(20, "one", "a", false);
    make_live();
    Pane *a = pane_by_id("a");
    u64 a_gen = a->gen;
    ghostty_terminal_vt_write(a->term, (const u8 *)"first\r\nsecond\r\n", 15);
    MarkPlace place = mark_place_make(a, true, (Point){0, 1});
    switch_to("session:other", "one", "b", true);
    MarkPlace copy = mark_place_copy(&place);
    Point at = {0};
    expect_true(mark_place_point(&copy, a, true, &at) && at.y == 1, "a place in a kept pane can be jumped to");
    mark_place_free(&copy), mark_place_free(&place);
    expect_true(app.kept_count == 4 && !strcmp(app.kept_session_id, "session:test"), "the session left is kept");
    expect_true(pane_by_gen(a_gen) == NULL && a->kept, "a kept pane isn't one of the session shown");
    expect_true(pane_count_streams() == app.pane_count + 4 && app_pane_by_gen(a_gen) == a, "its stream is still read");
    expect_true(!a->owned && !a->asked_w, "its size is anybody's");
    make_live();
    switch_to("session:test", "one", "a", true);
    expect_true(pane_by_id("a") == a && !a->kept && a->w > 0 && a->owned, "gone back to: the same panes, shown");
    expect_true(!strcmp(app.kept_session_id, "session:other"), "and the other one is kept now");
    make_live();
    switch_to("session:third", "one", "a", true);
    expect_true(!strcmp(app.kept_session_id, "session:test") && app.kept_count == 4, "only the last one left is kept");
    make_live();
    switch_to("session:test", "one", "a", false);
    expect_true(!app.kept_session_id[0] && !app.kept_count, "a session that ended isn't kept");
    session_drop_state();
}

s32 main(void)
{
    s32 sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets))
    {
        printf("FAIL no socket\n");
        return 1;
    }
    options_default();
    app.rex.ws.fd = sockets[0]; // (the requests go there, and nobody answers but the test)
    app.rex.max_message = 1 << 20;
    app.cols = 100, app.rows = 40;
    screen_resize(&app.scr, app.cols, app.rows);
    copy_text(app.session_id, sizeof app.session_id, "session:test");

    apply(1, "one", "a", false);
    expect("the first view", "one", "a");

    view_focus(NULL, "b");
    expect("at once", "one", "b");
    apply(1, "one", "a", false);
    expect("a view from before, its answer not here yet", "one", "b");
    answer(3);
    apply(2, "one", "a", false);
    expect("a view from before, after the answer", "one", "b");
    apply(3, "one", "b", false);
    expect("the view with it", "one", "b");
    expect_true(!strcmp(target_previous_buffer(), "a"), "the pane left is the previous one");
    expect_true(target_used_order("b") > target_used_order("a") && target_used_order("a") > target_used_order("c"),
                "the buffers in the order they were used");

    view_focus(NULL, "c");
    view_focus(NULL, "a");
    answer(4);
    apply(4, "one", "c", false);
    expect("two moves, the first one answered", "one", "a");
    answer(5);
    apply(5, "one", "a", false);
    expect("two moves, both answered", "one", "a");
    apply(6, "one", "c", false);
    expect("another client's focus", "one", "c");

    app.view_pending = false;
    view_focus(NULL, "b");
    answer_error();
    expect_true(app.view_pending, "a move that failed asks for the view");
    apply(6, "one", "c", false);
    expect("a move that failed", "one", "c");

    view_focus("two", NULL);
    expect("a tab at once", "two", "d");
    expect_true(!strcmp(app.previous_tab, "one"), "the tab left is the previous one");
    view_focus(NULL, "a");
    expect("a pane of another tab", "one", "a");
    view_focus_forget();
    apply(1, "two", "d", false);
    expect("another connection's view", "two", "d");
    view_on_focused(&(u32){app.focus_run - 1}, NULL, NULL);
    expect_true(app.focus_pending == 0, "an answer from before doesn't count");

    apply(8, "one", "a", true);
    view_focus(NULL, "e");
    expect("a floating pane waits for Rex", "one", "a");
    apply(9, "one", "e", true);
    expect("a floating pane, when Rex says so", "one", "e");

    // what is on screen is drawn again only when it changed
    apply(10, "one", "a", false);
    app.layout_dirty = false;
    apply(11, "one", "a", false);
    expect_true(!app.layout_dirty, "the same view again draws no pane");
    view_focus(NULL, "b");
    expect_true(!app.layout_dirty && app.borders_dirty, "a focus change draws the borders, not everything");
    view_focus("two", NULL);
    expect_true(app.layout_dirty, "another tab draws everything");

    // the direction, as Rex: of several panes there, the one focused last
    view_focus_forget();
    apply(12, "one", "c", false);
    apply(13, "one", "a", false);
    Pane *to = pane_to_focus(pane_by_id("a"), 3);
    expect_true(to && !strcmp(to->block_id, "c"), "right of a: c, focused after b");
    expect_true(!pane_to_focus(pane_by_id("a"), 0), "nothing on the left");
    const char *next = view_block_after(-1);
    expect_true(next && !strcmp(next, "c"), "before the first pane: the last");

    test_kept_session();

    if (!failures)
    {
        printf("focus: all passed\n");
    }
    return failures != 0;
}
