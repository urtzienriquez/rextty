// The tutor (tutor.c and doc/tutor.txt): every mark in the text is an exercise and every exercise has one mark, each
// lesson has its tag, the marks show ✗ and ✓, and events do the exercises in their lesson's order.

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

// how many times {x:name} is in the text
static s32 marks_of(const char *name)
{
    char mark[64];
    snprintf(mark, sizeof mark, "{x:%s}", name);
    s32 count = 0;
    for (const char *s = help_tutor_text; (s = strstr(s, mark)); s++)
    {
        count++;
    }
    return count;
}

static void check_marks(void)
{
    for (u64 i = 0; i < array_count(tutor_exercises); i++)
    {
        char what[200];
        snprintf(what, sizeof what, "exercise %s has one mark in tutor.txt (%d)", tutor_exercises[i].name,
                 marks_of(tutor_exercises[i].name));
        CHECK(what, marks_of(tutor_exercises[i].name) == 1);
        for (u64 j = i + 1; j < array_count(tutor_exercises); j++)
        {
            snprintf(what, sizeof what, "exercise %s twice", tutor_exercises[i].name);
            CHECK(what, strcmp(tutor_exercises[i].name, tutor_exercises[j].name) != 0);
        }
    }
    for (const char *s = help_tutor_text; (s = strstr(s, "{x:")); s++)
    {
        const char *end = strchr(s, '}');
        char name[64];
        snprintf(name, sizeof name, "%.*s", end ? (s32)(end - s - 3) : 0, s + 3);
        bool known = false;
        for (u64 i = 0; i < array_count(tutor_exercises); i++)
        {
            known = known || !strcmp(tutor_exercises[i].name, name);
        }
        char what[200];
        snprintf(what, sizeof what, "the mark {x:%s} is an exercise", name);
        CHECK(what, known);
    }
    for (s32 lesson = 1; lesson <= (s32)array_count(tutor_lessons); lesson++)
    {
        char tag[32], what[64];
        snprintf(tag, sizeof tag, "*tutor-%d*", lesson);
        snprintf(what, sizeof what, "lesson %d has its tag", lesson);
        CHECK(what, strstr(help_tutor_text, tag) != NULL);
        snprintf(what, sizeof what, "lesson %d has exercises", lesson);
        CHECK(what, !tutor_lesson_is_done(lesson));
    }
}

// every |link| in the lessons names a tag of the help
static void check_links(void)
{
    help_load();
    for (const char *s = help_tutor_text; (s = strchr(s, '|')); s++)
    {
        u64 size = help_mark_starts(help_tutor_text, s) ? help_mark_size(s + 1, '|') : 0;
        if (!size)
        {
            continue;
        }
        char name[HELP_MAX_TAG], what[200];
        snprintf(name, sizeof name, "%.*s", (s32)size, s + 1);
        snprintf(what, sizeof what, "tutor.txt: |%s| links to no tag", name);
        CHECK(what, help_tag_find(name, false) >= 0);
        s += size + 1;
    }
}

static s32 done_count(void)
{
    s32 count = 0;
    for (u64 i = 0; i < array_count(tutor_exercises); i++)
    {
        count += tutor_state.done[i];
    }
    return count;
}

static void check_events(void)
{
    tutor_note("n:terminal");
    CHECK("nothing counts before :tutor", done_count() == 0);
    tutor_state.started = true;
    tutor_note("mode");
    CHECK("an exercise waits for the one before it", done_count() == 0);
    tutor_note("n:terminal");
    tutor_note("mode");
    tutor_note("normal-once");
    CHECK("lesson 1 in order", tutor_lesson_is_done(1) && done_count() == 3);
    tutor_note("panezoom");
    CHECK("zoom waits for split and focus", done_count() == 3);
    tutor_note("panesplit");
    tutor_note("panenavigate");
    tutor_note("panezoom");
    tutor_note("panezoom");
    CHECK("zoom, then unzoom: one event each", done_count() == 7);
    tutor_note("lua");
    CHECK("one event does one exercise of a lesson", done_count() == 8);
    copy_text(app.session_label, sizeof app.session_label, "elsewhere");
    tutor_note("sessions");
    tutor_note("sessionnew");
    tutor_note("session_changed");
    CHECK("back counts only in the tutor's session", done_count() == 10);
    copy_text(app.session_label, sizeof app.session_label, TUTOR_SESSION);
    tutor_note("session_changed");
    CHECK("back in the tutor's session", done_count() == 11);

    Buffer b = {0};
    tutor_text(&b, false);
    buffer_append_byte(&b, 0);
    CHECK("done shows ✓", strstr((const char *)b.p, "✓ 1. Move to the shell") != NULL);
    CHECK("not done shows ✗", strstr((const char *)b.p, "✗ 1. `gg` goes to the top") != NULL);
    CHECK("no marker is left", !strstr((const char *)b.p, "{x:"));
    buffer_free(&b);

    CHECK("next: the first lesson not done", tutor_next_lesson() == 2);
    CHECK("a lesson by name", tutor_lesson_find("panes") == 3 && tutor_lesson_find("9") == 9);
    CHECK("no such lesson", tutor_lesson_find("10") == 0 && tutor_lesson_find("nope") == 0);
}

s32 main(void)
{
    char data[] = "/tmp/rextty-tutor-test-XXXXXX"; // (the lessons' file goes here, not in the user's data folder)
    if (!mkdtemp(data) || setenv("XDG_DATA_HOME", data, 1))
    {
        printf("FAIL a data folder for the test\n");
        return 1;
    }
    check_marks();
    check_links();
    check_events();
    char path[200];
    snprintf(path, sizeof path, "%s/rextty/tutor.txt", data);
    remove(path);
    snprintf(path, sizeof path, "%s/rextty", data);
    rmdir(path);
    rmdir(data);
    if (failures)
    {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("tutor: all passed\n");
    return 0;
}
