// The keymap rextty builds itself (keymap_build_local) and the bindings it sends Rex: keys split from the defaults
// table ("L c") and from init.lua ("ctrl+b>c").

#include "../src/rextty.c"
#include "frontend_none.c"

static s32 failures;

#define CHECK(what, cond)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            printf("FAIL %s\n", what);                                                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void expect_json(const char *keys, bool is_default, const char *want)
{
    Buffer b = {0};
    if (is_default)
    {
        keymap_default_keys_json(&b, keys);
    }
    else
    {
        keymap_user_keys_json(&b, keys);
    }
    buffer_append_byte(&b, 0);
    char what[200];
    snprintf(what, sizeof what, "'%s' as JSON: got %s, want %s", keys, (char *)b.p, want);
    CHECK(what, !strcmp((char *)b.p, want));
    buffer_free(&b);
}

// the binding built for these keys (spelled as rextty spells them, joined with spaces) and action, or NULL
static const Binding *binding_of(const char *spelled, const char *action, const char *source)
{
    for (s32 i = 0; i < keymap_state.binding_count; i++)
    {
        const Binding *b = &keymap_state.bindings[i];
        char joined[200] = "";
        u64 used = 0;
        for (s32 k = 0; k < b->key_count; k++)
        {
            text_append(joined, sizeof joined, &used, k ? " " : "", b->spell[k]);
        }
        if (!strcmp(joined, spelled) && !strcmp(b->action, action) && !strcmp(b->source, source))
        {
            return b;
        }
    }
    return NULL;
}

s32 main(void)
{
    options_default();
    char leader[48];
    keymap_leader_name(leader, sizeof leader);
    char want[200];
    snprintf(want, sizeof want, "[\"%s\",\"c\"]", leader);
    expect_json("L c", true, want);
    snprintf(want, sizeof want, "[\"%s\",\"p\",\"o\"]", leader);
    expect_json("L p o", true, want);
    expect_json("ctrl+alt+l", true, "[\"ctrl+alt+l\"]");
    expect_json("ctrl+b>c", false, "[\"ctrl+b\",\"c\"]");
    expect_json("ctrl+b", false, "[\"ctrl+b\"]");
    expect_json(">>x", false, "[\">\",\"x\"]"); // (a key can be ">" itself)
    expect_json("ctrl+b>>", false, "[\"ctrl+b\",\">\"]");

    CHECK("a binding of one's own", !keymap_user_set("n", "<C-b>x", "pane.zoom", NULL, 0, "mine"));
    CHECK("too long a binding", !keymap_user_set("n", "abcdefghi", "pane.zoom", NULL, 0, NULL));
    CHECK("a default taken away", !keymap_user_del("n", "<leader>po"));
    CHECK("a default replaced", !keymap_user_set("n", "<leader>u", "pane.zoom", NULL, 0, "mine"));
    keymap_build_local();
    const Binding *mine = binding_of("ctrl+b x", "pane.zoom", "rextty-init");
    CHECK("init.lua's binding is built", mine && mine->ok && !strcmp(mine->mode, "normal"));
    const Binding *too_long = binding_of("a b c d e f g h", "pane.zoom", "rextty-init");
    CHECK("a binding past KEYMAP_MAX_KEYS keys is kept off", too_long && !too_long->ok);
    snprintf(want, sizeof want, "%s p o", leader);
    const Binding *removed = binding_of(want, "rextty.cmd", "rextty");
    CHECK("the default is built, and taken away", removed && !removed->ok);
    snprintf(want, sizeof want, "%s p f", leader);
    const Binding *kept = binding_of(want, "rextty.cmd", "rextty");
    CHECK("a default next to it stays", kept != NULL);
    snprintf(want, sizeof want, "%s 3", leader);
    const Binding *args = binding_of(want, "rextty.cmd", "rextty");
    CHECK("a default runs its command line", args && !strcmp(args->args, "{\"command\":\"tabnext 3\"}"));
    char what[200];
    CHECK("and is shown as it",
          action_title(args->action, args->args, what, sizeof what) && !strcmp(what, ":tabnext 3"));
    const Binding *colon = binding_of("shift+;", "rextty.cmdline", "rextty");
    CHECK("':' opens the command line", colon && colon->ok);
    Buffer line = {0};
    CHECK("a Rex action's command line", action_command_line("pane.split", "{\"direction\":\"down\"}", &line) &&
                                             !strcmp((char *)line.p, "panesplit down"));
    buffer_free(&line);
    CHECK("an action needing arguments runs no command without them", !action_command_line("pane.focus", NULL, &line));
    buffer_free(&line);
    snprintf(want, sizeof want, "%s u", leader);
    const Binding *replaced = binding_of(want, "rextty.cmd", "rextty");
    const Binding *replacing = binding_of(want, "pane.zoom", "rextty-init");
    KeymapInfo info;
    CHECK("a replaced default is not in force",
          replaced && keymap_get((s32)(replaced - keymap_state.bindings), &info) && !info.ok && !info.desc);
    CHECK("what replaced it is, with its desc", replacing &&
                                                    keymap_get((s32)(replacing - keymap_state.bindings), &info) &&
                                                    info.ok && info.desc && !strcmp(info.desc, "mine"));
    keymap_free();
    keymap_user_clear();

    // a pane's own keys (paneplugin.c): rextty's paneplugins bind theirs to the focused pane, and only to it
    app_clean = true;
    config_setup();
    copy_text(app.focused, sizeof app.focused, "help-block");
    for (u64 i = 0; i < array_count(paneplugin_builtin); i++)
    {
        snprintf(what, sizeof what, "rextty's %s paneplugin runs", paneplugin_builtin[i].panetype);
        normal_map_clear_pane("help-block");
        clear_error();
        paneplugin_run("help-block", paneplugin_builtin[i].panetype);
        CHECK(what, !error_message()[0] && normal_bind_count > (s32)array_count(normal_defaults));
    }
    Key heading[2] = {{']', 0}, {']', 0}};
    paneplugin_run("help-block", "help");
    normal_state.sequence_count = 2;
    memcpy(normal_state.seq, heading, sizeof heading);
    const Bind *exact;
    bool longer;
    normal_lookup(&exact, &longer);
    CHECK("in the help, ]] is a heading", exact && exact->cmd == M_NEXT_HEADING);
    CHECK("and q closes it", normal_pane_key_starts((Key){'q', 0}));
    copy_text(app.focused, sizeof app.focused, "shell-block");
    normal_lookup(&exact, &longer);
    CHECK("in another pane, ]] is the next prompt", exact && exact->cmd == M_NEXT_PROMPT);
    CHECK("and q isn't the help's", !normal_pane_key_starts((Key){'q', 0}));
    normal_state.sequence_count = 0;
    config_run("rextty.keymap.set('t', 'x', ':tabnew', { pane = true })"); // (an error: notified)
    CHECK("a pane's key is NORMAL mode's", !normal_pane_key_starts((Key){'x', 0}));
    config_run("rextty.keymap.set('n', 'x', ':tabnew', { pane = true })");
    CHECK("of the focused pane", normal_pane_key_starts((Key){'x', 0}));
    normal_map_clear_pane("shell-block");
    normal_map_clear_pane("help-block");
    for (s32 i = 0; i < normal_bind_count; i++)
    {
        CHECK("the pane's keys go with it", !normal_binds[i].pane[0]);
    }
    config_teardown();
    if (!failures)
    {
        printf("keymap: all passed\n");
    }
    return failures != 0;
}
