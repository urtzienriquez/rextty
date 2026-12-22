// Hidden panes (session/hidden.c): the moves that make a tab's layout again, the order :panenext goes in, and what
// Rex's list of blocks says is hidden.

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect_text(const char *what, const char *got, const char *want)
{
    if (strcmp(got, want))
    {
        printf("FAIL %s: %s (want %s)\n", what, got, want);
        failures++;
    }
}

static Json *parse(const char *text)
{
    Json *json = json_parse(text, strlen(text));
    if (!json)
    {
        printf("FAIL the test's text isn't JSON: %s\n", text);
        exit(1);
    }
    return json;
}

static void set_hidden(const char *ids)
{
    Buffer b = {0};
    buffer_append_text(&b, "{\"blocks\":[");
    for (const char *id = ids; *id; id++)
    {
        buffer_printf(&b, "%s{\"block_id\":\"%c\",\"label\":\"shell\",\"placement\":\"detached\"}", id > ids ? "," : "",
                      *id);
    }
    buffer_append_text(&b, "]}");
    Json *reply = parse((char *)b.p);
    hidden_set(reply);
    json_free(reply);
    buffer_free(&b);
}

// the moves for a layout whose panes `placed` are in the tab and `hidden` are not: "b>a h.3" is b after a, side by side
static void moves(const char *what, const char *layout, const char *placed, const char *hidden, const char *want)
{
    set_hidden(hidden);
    Json *node = parse(layout);
    ArenaTemp scratch = scratch_begin(NULL);
    HiddenPlan plan = {.arena = scratch.arena};
    for (const char *id = placed; *id; id++)
    {
        hidden_plan_place(&plan, arena_push_text(scratch.arena, id, 1));
    }
    hidden_plan_layout(&plan, node, 0);
    char got[400] = "";
    for (s32 i = 0; i < plan.move_count; i++)
    {
        const HiddenMove *move = &plan.moves[i];
        u64 used = strlen(got);
        snprintf(got + used, sizeof got - used, "%s%s%s%s %c%.1f", used ? ", " : "", move->block_id,
                 move->after ? ">" : "<", move->anchor, move->vertical ? 'v' : 'h', move->ratio);
    }
    expect_text(what, got, want);
    scratch_end(scratch);
    json_free(node);
}

#define PANE(id) "{\"block_id\":\"" id "\"}"
#define SPLIT(direction, ratio, before, after)                                                                         \
    "{\"split\":{\"direction\":\"" direction "\",\"ratio\":" ratio ",\"before\":" before ",\"after\":" after "}}"

int main(void)
{
    // a | (b over (c | d))
    const char *layout = SPLIT("horizontal", "0.3", PANE("a"),
                               SPLIT("vertical", "0.7", PANE("b"), SPLIT("horizontal", "0.4", PANE("c"), PANE("d"))));
    moves("one left of a whole tab", layout, "a", "bcd", "b>a h0.3, c>b v0.7, d>c h0.4");
    moves("the last one left", layout, "d", "abc", "a<d h0.3, b<d v0.7, c<d h0.4");
    moves("one pane back", layout, "abc", "d", "d>c h0.4");
    moves("beside a split: its nearest pane", layout, "acd", "b", "b<c v0.7");
    moves("nothing hidden", layout, "abcd", "", "");
    moves("one that ended is left out", layout, "a", "cd", "c>a h0.3, d>c h0.4");
    moves("a whole side ended", layout, "a", "", "");

    // placed ones and blocks that are no terminals aren't hidden panes
    Json *reply = parse("{\"blocks\":[{\"block_id\":\"p\",\"placement\":\"placed\"},"
                        "{\"block_id\":\"f\",\"placement\":\"detached\",\"creator_name\":\"com.superlogical.fs\"},"
                        "{\"block_id\":\"h\",\"placement\":\"detached\",\"label\":\"logs\"}]}");
    hidden_set(reply);
    json_free(reply);
    expect_text("one hidden", app.hidden_count == 1 ? app.hidden[0].block_id : "not one", "h");
    expect_text("its name", hidden_name("h") ? hidden_name("h") : "none", "logs");

    // next and previous, round the ends, from a pane that isn't hidden itself
    set_hidden("bdf");
    expect_text("next", hidden_step("c", 1), "d");
    expect_text("previous", hidden_step("c", -1), "b");
    expect_text("next past the last", hidden_step("g", 1), "b");
    expect_text("previous past the first", hidden_step("a", -1), "f");
    set_hidden("");
    expect_text("none", hidden_step("c", 1) ? "one" : "none", "none");

    hidden_free();
    arena_release(app.arena);
    printf("hidden: %d failed\n", failures);
    return failures > 0;
}
