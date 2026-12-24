// The terminal front end (apps/tui): what the host terminal sends, cut anywhere, and the images sent on to it.

#include <sys/ioctl.h>
#include <termios.h>
#include <zlib.h>

#ifdef __SANITIZE_ADDRESS__
#include <sanitizer/asan_interface.h>
#endif

#include "../src/rextty.c"
#include "frontend_none.c"

#include "../src/apps/tui/term.h"
#include "../src/apps/tui/tui.h"
#include "../src/apps/tui/host_images.h"

#include "../src/apps/tui/term.c"
#include "../src/apps/tui/tui.c"
#include "../src/apps/tui/host_images.c"

static Pane *pane_make(void)
{
    static Pane *list[1];
    Pane *pane = pane_new("block:tui", "block:tui");
    GhosttyTerminal term;
    ghostty_terminal_new(NULL, &term, 40, 10);
    ghostty_terminal_resize(term, 40, 10, 8, 16);
    u8 *bytes = NULL;
    u64 size = 0;
    ghostty_snapshot_encode_alloc(term, NULL, &bytes, &size);
    pane->state = PANE_SNAPSHOT, pane->w = 40, pane->h = 10, pane->gen = 7;
    pane_on_stream_bytes(pane, bytes, size);
    pane_history_finish(pane);
    ghostty_free(NULL, bytes, size);
    ghostty_terminal_free(term);
    list[0] = pane;
    app.panes = list, app.pane_count = 1;
    copy_text(app.focused, sizeof app.focused, pane->block_id);
    copy_text(app.focused_buffer, sizeof app.focused_buffer, pane->buffer_id);
    return pane;
}

// the text on its way to the program is this, and goes
static bool program_gets(const char *want)
{
    Buffer *parts = &pane_input_queue(app.session_id, "block:tui")->parts;
    Buffer got = {0};
    for (u64 at = 0; at < parts->len;)
    {
        u64 size = strcspn((char *)parts->p + at, "\n");
        Json *part = json_parse((char *)parts->p + at, size);
        buffer_append_text(&got, json_get_str(part, "text", ""));
        json_free(part);
        at += size + 1;
    }
    bool same = got.len == strlen(want) && (!got.len || !memcmp(got.p, want, got.len));
    buffer_free(&got);
    buffer_clear(parts);
    return same;
}

static void host_types(const char *text, u64 size)
{
    tui_on_stdin((const u8 *)text, size);
}

// a paste, whatever reads it comes in
static void expect_paste(void)
{
    static const char input[] = "a\x1b[200~one\ntwo \x1b[2\x1b[201~b";
    static const char want[] = "aone\ntwo \x1b[2b";
    app.opt.paste_protection = false;
    for (u64 cut = 0; cut < sizeof input; cut++)
    {
        if (cut == 2)
        {
            continue; // (an ESC alone is the escape key: it doesn't wait)
        }
        host_types(input, cut);
        host_types(input + cut, sizeof input - 1 - cut);
        CHECK("a paste cut in two", program_gets(want));
        CHECK("nothing left of it", !app.in_paste && !app.pending_in.len);
    }
    host_types(input, 3);
    for (u64 i = 3; i < sizeof input - 1; i++)
    {
        host_types(input + i, 1);
    }
    CHECK("a paste a byte at a time", program_gets(want));
    buffer_append_text(&app.paste, "left by one that a question cut short");
    host_types("\x1b[200~", 6);
    CHECK("a paste starts empty", !app.paste.len);
    host_types("\x1b[201~", 6);
}

// two batches of questions: the answers of both are rextty's, not the program's
static void expect_answers(void)
{
    static const char answer[] = "\x1b[?62;4c";
    host.asking = 2;
    host_types(answer, sizeof answer - 1);
    CHECK("the first batch", host.asking == 1);
    host_types(answer, sizeof answer - 1);
    CHECK("both", host.asking == 0 && program_gets(""));
    static const char *const broken[] = {"\x1b]10;rgb:\x1b\\", "\x1b]4;999999999999;rgb:1/2/3\x1b\\", "\x1b]4;\x1b\\",
                                         "\x1b]11;rgb:ffff/ffff\x07", "\x1b]11;"};
    for (u64 i = 0; i < array_count(broken); i++)
    {
        host_types(broken[i], strlen(broken[i])); // (the sanitizer says if it reads past them)
    }
}

static s32 images_sent(void)
{
    Buffer out = {0};
    host_image_frame(&out, false);
    s32 count = 0;
    for (const u8 *at = out.p; at && (at = memmem(at, out.len - (u64)(at - out.p), "a=t,t=d", 7)); at++)
    {
        count++;
    }
    buffer_free(&out);
    return count;
}

// an image is sent once, and one whose pixels change again only after a while
static void expect_images(void)
{
    Pane *pane = pane_make();
    static const char image[] = "\x1b[H\x1b_Gf=24,s=1,v=1,a=T,q=2,i=1,p=1,c=2,r=2;AAAA\x1b\\";
    s32 sent[5];
    for (s32 i = 0; i < 5; i++)
    {
        if (i != 1 && i != 4)
        {
            pane_on_stream_bytes(pane, (const u8 *)image, sizeof image - 1);
        }
        host_image_resend_at = i == 3 ? INFINITY : 0;
        ghostty_render_state_update(pane->rs, pane->term);
        pane_images_update(pane);
        sent[i] = images_sent();
        CHECK("one waits", host_image_waits == (i == 3));
    }
    CHECK("sent, not again, changed, too soon, then",
          sent[0] == 1 && !sent[1] && sent[2] == 1 && !sent[3] && sent[4] == 1);
    app.pane_count = 0;
    pane_free(pane);
    Buffer out = {0};
    host_image_finish(&out);
    buffer_free(&out);
}

// two images that change at every frame are sent in turns
static void expect_images_in_turns(void)
{
    Pane *pane = pane_make();
    static const char images[] = "\x1b[H\x1b_Gf=24,s=1,v=1,a=T,q=2,i=1,p=1,c=2,r=2;AAAA\x1b\\"
                                 "\x1b_Gf=24,s=1,v=1,a=T,q=2,i=2,p=1,c=2,r=2;AAAA\x1b\\";
    u64 changed[3] = {0}; // (by image: how often it was sent)
    for (s32 i = 0; i < 9; i++)
    {
        pane_on_stream_bytes(pane, (const u8 *)images, sizeof images - 1);
        ghostty_render_state_update(pane->rs, pane->term);
        pane_images_update(pane);
        host_image_resend_at = 0;
        u32 before = host_image_next_id;
        images_sent();
        for (s32 k = 0; i > 0 && k < host_image_count; k++)
        {
            changed[host_images[k].id] += host_images[k].hid >= before;
        }
    }
    CHECK("each has its turn", changed[1] >= 3 && changed[2] >= 3);
    app.pane_count = 0;
    pane_free(pane);
    Buffer out = {0};
    host_image_finish(&out);
    buffer_free(&out);
}

// a joined emoji is two columns here and four on a host that doesn't join them: what is after it says its place
static void expect_text_after_an_emoji(void)
{
    Pane *pane = pane_make();
    static const char text[] = "\x1b[?2027h\x1b[H\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb|";
    pane_on_stream_bytes(pane, (const u8 *)text, sizeof text - 1);
    Buffer out = {0};
    screen_draw_pane(&app.scr, pane, true, 0, 1);
    screen_flush(&app.scr, &out, pane);
    CHECK("the bar's place", memmem(out.p, out.len, "\x1b[1;3H|", 7));
    buffer_free(&out);
    app.pane_count = 0;
    pane_free(pane);
}

// two answers in two reads: each counts once
static void expect_answers_dropped(void)
{
    s32 ends[2], input = dup(STDIN_FILENO);
    CHECK("a pipe", !pipe(ends));
    dup2(ends[0], STDIN_FILENO);
    CHECK("written", write(ends[1], "\x1b[?62;4c", 8) == 8);
    host.asking = 2;
    f64 began = time_now_ms();
    host_drop_answers();
    CHECK("the second is still waited for", host.asking == 1 && time_now_ms() - began > 100);
    host.asking = 0;
    dup2(input, STDIN_FILENO);
    close(input), close(ends[0]), close(ends[1]);
}

s32 main(void)
{
    app_clean = true;
    options_default();
    app.rex.ws.fd = -1;
    app.drag_div = -1;
    app_resize(40, 10, 8, 16);
    app.mode = MODE_TERMINAL;
    Pane *pane = pane_make();
    pane_input_queue(app.session_id, pane->buffer_id)->writing = true; // (nothing goes out: it stays there)
    expect_paste();
    expect_answers();
    expect_answers_dropped();
    expect_images_in_turns();
    expect_text_after_an_emoji();
    app.pane_count = 0;
    pane_free(pane);
    expect_images();
    if (!failures)
    {
        printf("tui: ok\n");
    }
    return failures != 0;
}
