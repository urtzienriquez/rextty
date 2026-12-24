// rextty inside a terminal: the host terminal (Ghostty) shows app.scr, and its
// input (legacy bytes or the kitty keyboard protocol) goes to the core.

static bool host_reply(const u8 *r, u64 n);

static Buffer tui_output;          // what we write to the host this frame
#define TUI_OUTPUT_KEPT (1u << 20) // its room is kept for the next one, unless an image made it larger

// the shortest time between two frames to the host (ms): 250 a second, above the refresh of the displays in use
// (to 240 Hz), so the host has a new frame for each of its own; at 8 ms a 144 Hz display showed one frame in seven
// twice. The host draws by vsync, so a frame it doesn't show costs little (measured: the same CPU as at 8 ms).
#define TUI_FRAME_MS 4.0

// how long input cut off mid-sequence waits for the rest (ms), as tmux's escape-time: a host's reply comes in one
// burst, but on a host without the kitty keyboard protocol alt+] is ESC ], the start of an OSC that never ends
#define TUI_ESCAPE_MS 50.0
static f64 tui_input_at; // when the host last sent input

static u8 tui_pane_kitty_flags(void);

// the focused pane's program asked for bracketed paste (the host may bracket pastes for rextty's own sake: NORMAL
// mode, the minibuffer; a program that didn't ask gets the text alone)
static bool tui_pane_wants_brackets(void)
{
    Pane *pane = pane_focused();
    return pane && pane->term && pane_mode_on(pane->term, GHOSTTY_MODE_BRACKETED_PASTE);
}

static void tui_on_stdin(const u8 *data, u64 n)
{
    buffer_append(&app.pending_in, data, n);
    Buffer in = app.pending_in;
    app.pending_in = (Buffer){0};
    const u8 *d = in.p;
    u64 len = in.len, i = 0;
    while (i < len)
    {
        if (app.in_paste)
        { // a bracketed paste: no keys inside it
            const u8 *end = memmem(d + i, len - i, "\x1b[201~", 6);
            u64 stop = end ? (u64)(end - d) + 6 : len > i + 5 ? len - 5 : i;
            if (!end && stop == i)
            { // (keep the tail for the next read: maybe the end marker)
                buffer_append(&app.pending_in, d + i, len - i);
                break;
            }
            u64 text_end = end ? (u64)(end - d) : stop;
            if (app_modal())
            {
                app_paste_line((const char *)d + i, text_end - i);
            }
            else if (app.opt.paste_protection && !tui_pane_wants_brackets())
            { // (whole: whether it has lines is known at its end)
                buffer_append(&app.paste, d + i, text_end - i);
                if (end)
                {
                    if (app.paste.len)
                    {
                        app_paste((const char *)app.paste.p, app.paste.len);
                    }
                    buffer_free(&app.paste);
                }
            }
            else
            {
                app_forward(d + i, (tui_pane_wants_brackets() || !end ? stop : (u64)(end - d)) - i);
            }
            i = stop;
            if (end)
            {
                app.in_paste = false;
            }
            continue;
        }
        InputKind kind;
        Key k;
        Mouse m;
        u64 used = key_next(d + i, len - i, &kind, &k, &m);
        if (kind == IN_INCOMPLETE)
        {
            if (len - i < 256)
            {
                buffer_append(&app.pending_in, d + i, len - i); // (wait for the rest)
            }
            else
            {
                app_forward(d + i, len - i);
            }
            break;
        }
        const u8 *raw = d + i;
        i += used;
        switch (kind)
        {
            case IN_MOUSE:
                if (!app_modal())
                {
                    key_flush_forward();
                    mouse_handle(&m);
                }
                break;
            case IN_PASTE:
                app.in_paste = true;
                buffer_free(&app.paste); // (one that a question cut short)
                if (tui_pane_wants_brackets())
                {
                    app_forward(raw, used);
                }
                break;
            case IN_OTHER:
                if (used == 3 && (!memcmp(raw, "\x1b[I", 3) || !memcmp(raw, "\x1b[O", 3)))
                {
                    app_report(raw, used); // (focus in or out)
                }
                else if (!host_reply(raw, used))
                {
                    app_forward(raw, used);
                }
                break;
            case IN_RELEASE:
                app_release(k, raw, used);
                break;
            case IN_KEY: {
                // the host sends kitty's form of keys like ctrl+[ (so ctrl+[ and escape differ);
                // a program that didn't ask for it gets the legacy form
                u8 legacy[16];
                u64 nl = 0;
                if (used > 3 && raw[0] == 0x1b && raw[1] == '[' && raw[used - 1] == 'u' &&
                    !(tui_pane_kitty_flags() & 1))
                {
                    nl = key_legacy(k, legacy, sizeof legacy);
                }
                if (nl)
                {
                    app_key(k, legacy, nl);
                }
                else
                {
                    app_key(k, raw, used);
                }
                break;
            }
            case IN_INCOMPLETE:
                break;
        }
    }
    key_flush_forward();
    buffer_free(&in);
}

// Input that waited TUI_ESCAPE_MS for the rest of a sequence was typed: ESC and the next byte are alt and that key,
// and what follows is read again as keys.
static void tui_flush_pending_input(void)
{
    Buffer in = app.pending_in;
    app.pending_in = (Buffer){0};
    u64 used = in.len;
    if (in.len >= 2 && in.p[0] == 0x1b && in.p[1] >= 0x20 && in.p[1] < 0x7f)
    {
        app_key(key_make(in.p[1], MOD_ALT), in.p, 2);
        used = 2;
    }
    else
    {
        app_forward(in.p, in.len); // (a character cut short: the program makes what it can of it)
    }
    tui_on_stdin(in.p + used, in.len - used); // (and key_flush_forward)
    buffer_free(&in);
}

static u8 tui_pane_kitty_flags(void)
{
    u8 f = 0;
    Pane *pane = pane_focused();
    if (pane && pane->term)
    {
        ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS, &f);
    }
    return f;
}

static void host_sync_modes(void)
{
    HostModes m = {0};
    Pane *pane = pane_focused();
    if (pane && pane->term)
    {
        m.cursor_keys = pane_mode_on(pane->term, GHOSTTY_MODE_CURSOR_KEYS);
        m.keypad = pane_mode_on(pane->term, GHOSTTY_MODE_KEYPAD_KEYS);
        m.bracketed_paste = pane_mode_on(pane->term, GHOSTTY_MODE_BRACKETED_PASTE);
        m.focus_events = pane_mode_on(pane->term, GHOSTTY_MODE_FOCUS_EVENT);
        ghostty_terminal_get(pane->term, GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS, &m.kitty_flags);
    }
    // the kitty keyboard protocol from the host: at least disambiguate (1), so ctrl+[
    // isn't escape, and alternate keys (4), so alt+shift+5 is alt+% (for the legacy form)
    if (app_modal() || app.mode == MODE_NORMAL)
    {
        m.kitty_flags = 1 | 4, m.bracketed_paste = true;
    }
    else if (app.opt.paste_protection)
    {
        m.bracketed_paste = true; // (rextty asks about a paste's lines: it must know a paste from typing)
    }
    else if (!(m.kitty_flags & 1))
    {
        m.kitty_flags |= 1 | 4;
    }
    m.mouse = app.opt.mouse;
    term_set_modes(&tui_output, &m);
}

// yanked text: to the host terminal's clipboard with OSC 52 (Ghostty allows it)
static void tui_set_clipboard(const char *text, u64 n)
{
    Buffer b = {0};
    buffer_append_text(&b, "\x1b]52;c;");
    buffer_append_base64(&b, text, n);
    buffer_append_text(&b, "\x1b\\");
    term_write(b.p, b.len);
    buffer_free(&b);
}

// one frame to the host; false when nothing changed (*held: a pane holds its output back, as in a synchronized update)
static bool tui_draw(bool *held_out)
{
    bool held = false;
    char title[400];
    static u64 images_seen;
    bool changed = app_compose(&held);
    *held_out = held;
    bool new_title = app_title(title, sizeof title);
    bool images = images_serial != images_seen || host_images_due(); // (they can change without any text)
    images_seen = images_serial;
    if (!changed && !new_title && !images)
    {
        return false;
    }
    bool repaint = app.scr.repaint;
    buffer_clear(&tui_output);
    host_sync_modes();
    if (new_title)
    {
        buffer_append_text(&tui_output, "\x1b]2;");
        buffer_append_text(&tui_output, title);
        buffer_append_text(&tui_output, "\x1b\\");
    }
    app.scr.no_scroll = host_images_shown();
    screen_flush(&app.scr, &tui_output, app.cursor_x >= 0 ? NULL : pane_focused());
    { // the images, in the same synchronized update as the text
        Buffer img = {0};
        host_image_frame(&img, repaint);
        if (img.len)
        {
            static const char end[] = "\x1b[?2026l";
            u64 e = sizeof end - 1;
            bool open = tui_output.len >= e && !memcmp(tui_output.p + tui_output.len - e, end, e);
            if (open)
            {
                tui_output.len -= e;
            }
            else
            {
                buffer_append_text(&tui_output, "\x1b[?2026h");
            }
            buffer_append(&tui_output, img.p, img.len);
            buffer_append_text(&tui_output, end);
        }
        buffer_free(&img);
    }
    if (app.cursor_x >= 0)
    { // the cursor goes in the prompt or the minibuffer
        buffer_printf(&tui_output, "\x1b[%d;%dH\x1b[%d q\x1b[?25h", app.cursor_y + 1, app.cursor_x + 1,
                      app.cursor_block ? 2 : 6);
        app.scr.cursor_shape = -1; // (the pane's again after)
        app.scr.cursor_on = true;
        app.scr.cursor_x = -1; // (re-place it next frame)
    }
    if (tui_output.len)
    {
        term_write(tui_output.p, tui_output.len);
    }
    if (tui_output.cap > TUI_OUTPUT_KEPT)
    {
        buffer_free(&tui_output);
    }
    return true;
}

// ---------------------------------------------------------------------------
// the host terminal's colors, asked at start and again when it says it went light or dark (mode 2031): with no
// theme, what the panes show (and Rex's terminals hear, app_theme); its light or dark picks a theme's either way

static struct
{
    GhosttyColorRgb fg, bg, cursor, pal[16];
    bool fg_ok, bg_ok, cursor_ok;
    s32 scheme; // 997's: 1 dark, 2 light
    s32 asking; // the batches of questions sent and not answered: a DA1 answer ends each
} host;

static void host_ask(void)
{
    Buffer b = {0};
    buffer_append_text(&b, "\x1b]10;?\x1b\\\x1b]11;?\x1b\\\x1b]12;?\x1b\\\x1b]4");
    for (s32 i = 0; i < 16; i++)
    {
        buffer_printf(&b, ";%d;?", i);
    }
    buffer_append_text(&b, "\x1b\\\x1b[?996n\x1b[c"); // (DA1 last: every terminal answers it, after the rest)
    term_write(b.p, b.len);
    buffer_free(&b);
    host.asking++;
}

// "rgb:RRRR/GGGG/BBBB" (1 to 4 hex digits each)
static bool host_parse_rgb(const char *s, u64 n, GhosttyColorRgb *c)
{
    if (n < 4 || memcmp(s, "rgb:", 4))
    {
        return false;
    }
    u8 v[3];
    u64 i = 4;
    for (s32 k = 0; k < 3; k++)
    {
        u32 x = 0, digits = 0;
        while (i < n && isxdigit((u8)s[i]) && digits < 4)
        {
            x = x * 16 + (u32)(isdigit((u8)s[i]) ? s[i] - '0' : (tolower((u8)s[i]) - 'a' + 10));
            i++, digits++;
        }
        if (!digits)
        {
            return false;
        }
        v[k] = (u8)(x * 255 / ((1u << (4 * digits)) - 1));
        if (k < 2 && (i >= n || s[i++] != '/'))
        {
            return false;
        }
    }
    *c = (GhosttyColorRgb){v[0], v[1], v[2]};
    return true;
}

// the host's colors in a pane's own terminal too (the 256 of them: its 16, then xterm's
// cube and grays), so what rextty works tui_output from it (dimming) is what the host shows
static void host_mirror(Pane *pane)
{
    if (!pane || !pane->term || !host.fg_ok || !host.bg_ok)
    {
        return;
    }
    GhosttyColorRgb pal[256];
    theme_default_palette(pal);
    memcpy(pal, host.pal, sizeof host.pal);
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &host.fg);
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &host.bg);
    ghostty_terminal_set(pane->term, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, pal);
}

// light or dark: what the host says, else what its background looks like
static void host_tell_scheme(void)
{
    f64 luma = (0.2126 * host.bg.r + 0.7152 * host.bg.g + 0.0722 * host.bg.b) / 255;
    theme_set_scheme(host.scheme ? host.scheme : host.bg_ok ? (luma < 0.5 ? 1 : 2) : 0);
}

static void host_apply(void)
{
    if (!host.fg_ok || !host.bg_ok || app.theme_on)
    {
        host_tell_scheme();
        return; // (a terminal that doesn't say: nothing to tell Rex; a theme: its colours, not the host's)
    }
    GhosttyColorRgb cur = host.cursor_ok ? host.cursor : host.fg;
    for (s32 i = 0; i < app.pane_count; i++)
    {
        host_mirror(app.panes[i]);
    }
    app_theme(&host.fg, &host.bg, &cur, host.pal, host.scheme);
    app_redraw_all(); // (unfocused panes fade in the colors now known)
    host_tell_scheme();
}

// a reply of the host's, taken (true) rather than given to the pane's program
static bool host_reply(const u8 *r, u64 n)
{
    const char *s = (const char *)r;
    if (n >= 6 && s[0] == 0x1b && s[1] == ']')
    { // OSC 10/11/12/4 ... ST or BEL
        u64 end = n - (s[n - 1] == 0x07 ? 1 : 2);
        s32 code = atoi(s + 2);
        const char *semi = memchr(s + 2, ';', end - 2);
        if (!semi)
        {
            return false;
        }
        u64 at = (u64)(semi + 1 - s);
        if (code == 10 || code == 11 || code == 12)
        {
            GhosttyColorRgb c;
            if (!host_parse_rgb(s + at, end - at, &c))
            {
                return code == 10 || code == 11 || code == 12;
            }
            if (code == 10)
            {
                host.fg = c, host.fg_ok = true;
            }
            else if (code == 11)
            {
                host.bg = c, host.bg_ok = true;
            }
            else
            {
                host.cursor = c, host.cursor_ok = true;
            }
            return true;
        }
        if (code == 4)
        { // 4;N;rgb:... (one answer each, or several in one)
            while (at < end)
            {
                s32 idx = atoi(s + at);
                const char *c1 = memchr(s + at, ';', end - at);
                if (!c1)
                {
                    break;
                }
                u64 cs = (u64)(c1 + 1 - s), ce = cs;
                while (ce < end && s[ce] != ';')
                {
                    ce++;
                }
                GhosttyColorRgb c;
                if (idx >= 0 && idx < 16 && host_parse_rgb(s + cs, ce - cs, &c))
                {
                    host.pal[idx] = c;
                }
                at = ce + 1;
            }
            return true;
        }
        return false;
    }
    if (n >= 8 && !memcmp(s, "\x1b[?997;", 7) && s[n - 1] == 'n')
    { // light or dark, asked or not
        host.scheme = s[7] == '2' ? 2 : 1;
        if (app.theme_on)
        {
            host_tell_scheme(); // (its colours now are the theme's: only which one)
        }
        else if (!host.asking)
        {
            host_ask(); // (it switched: its colors again)
        }
        return true;
    }
    if (n >= 4 && s[1] == '[' && s[2] == '?' && s[n - 1] == 'c')
    { // DA1: the answers are in
        if (!host.asking)
        {
            return false;
        }
        if (--host.asking == 0)
        {
            host_apply();
        }
        return true;
    }
    return false;
}

// (the frontend.h functions: a terminal has no font, no defaults and nothing in a pane of its own)
static void tui_pane_created(Pane *pane)
{
    if (app.theme_on)
    {
        theme_mirror_pane(pane);
    }
    else
    {
        host_mirror(pane); // (the host terminal's colors, once it has said them)
    }
    app_theme_pane(pane);
}

static void tui_theme_changed(const Theme *theme)
{
    bool was = term_colors_changed;
    term_set_colors(theme);
    if (!theme && was)
    {
        host_ask(); // (the host's own colours again: what are they now)
    }
}

static void tui_restore_terminal(void)
{
    term_restore();
}

// rextty ends before its loop began: the host's answers are read here, or the user's shell gets them as typed
static void host_drop_answers(void)
{
    Buffer answers = {0};
    u64 counted = 0;                    // (up to the end of the last one)
    f64 deadline = time_now_ms() + 200; // (a round trip over ssh; a host that never answers)
    while (host.asking && fd_wait(STDIN_FILENO, POLLIN, deadline))
    {
        buffer_reserve(&answers, 4096);
        s64 size = read(STDIN_FILENO, answers.p + answers.len, 4096);
        if (size <= 0)
        {
            break;
        }
        answers.len += (u64)size;
        const u8 *last = memmem(answers.p + counted, answers.len - counted, "\x1b[?", 3); // (DA1: ESC [ ? 6 2 ; ... c)
        while (last && host.asking)
        {
            u64 left = answers.len - (u64)(last - answers.p), i = 3;
            while (i < left && (isdigit(last[i]) || last[i] == ';'))
            {
                i++;
            }
            if (i < left && last[i] == 'c')
            {
                host.asking--;
                counted = (u64)(last - answers.p) + i;
            }
            last = memmem(last + 3, left - 3, "\x1b[?", 3);
        }
    }
    buffer_free(&answers);
}

static s32 tui_run(const char *name)
{
    options_default();
    if (term_setup())
    {
        fprintf(stderr, "rextty: not a terminal\n");
        return 1;
    }
    s32 cols, rows, cw, ch;
    term_size(&cols, &rows, &cw, &ch);
    app_resize(cols, rows, cw, ch);
    // asked before init.lua's theme is sent: the host answers in order, so with its own colours, not the theme's
    term_write("\x1b[?2031h", 8); // (tell us when it goes light or dark)
    host_ask();
    if (app_start(name))
    {
        host_drop_answers();
        term_restore();
        fprintf(stderr, "rextty: %s\n", error_message());
        app_finish();
        buffer_free(&tui_output);
        return 1;
    }
    term_write("\x1b[22;0t", 7); // (save the terminal's title, to put it back at the end)

    Arena *poll_arena = arena_create(4096); // (the lists only grow: a new pair when there are more panes)
    struct pollfd *fds = NULL;
    u64 *gens = NULL;
    s32 fd_capacity = 0;
    bool held = false;
    s32 timeout = 0;
    // Frames are paced as Ghostty's renderer is by vsync: one as soon as anything changes, unless the last went out
    // less than a frame ago; then the changes wait for the next frame (a flood of output makes one frame per
    // display refresh, not one per read, and the host terminal isn't kept busy with frames nobody sees)
    f64 last_frame_at = -TUI_FRAME_MS;
    bool frame_waiting = false;
    while (!app.quit)
    {
        s32 async_pipes[64];
        s32 async_count = async_fds(async_pipes, (s32)array_count(async_pipes));
        s32 need = 3 + pane_count_streams() + async_count;
        if (need > fd_capacity)
        {
            fd_capacity = need + 8;
            fds = arena_push_array(poll_arena, struct pollfd, fd_capacity);
            gens = arena_push_array(poll_arena, u64, fd_capacity);
        }
        s32 fd_count = 0;
        fds[fd_count++] = (struct pollfd){STDIN_FILENO, POLLIN, 0};
        fds[fd_count++] = (struct pollfd){term_signal_fd(), POLLIN, 0};
        fds[fd_count++] = (struct pollfd){app.reconnecting ? -1 : app.rex.ws.fd, POLLIN, 0};
        for (s32 i = 0; i < pane_count_streams(); i++)
        {
            Pane *pane = pane_stream_at(i);
            if (pane->ws.fd >= 0 && pane->state != PANE_CLOSED)
            {
                gens[fd_count] = pane->gen;
                fds[fd_count++] = (struct pollfd){pane->ws.fd, POLLIN, 0};
            }
        }
        s32 first_async = fd_count; // (the pipes of Lua's programs, after the panes')
        for (s32 i = 0; i < async_count; i++)
        {
            fds[fd_count++] = (struct pollfd){async_pipes[i], POLLIN, 0};
        }
        s32 wait = held ? MIN(timeout, 8) : timeout;
        if (app.pending_in.len && !app.in_paste)
        {
            s32 left = (s32)(tui_input_at + TUI_ESCAPE_MS - time_now_ms()) + 1;
            wait = wait < 0 ? MAX(left, 0) : MIN(wait, MAX(left, 0));
        }
        if (frame_waiting)
        {
            s32 left = (s32)(last_frame_at + TUI_FRAME_MS - time_now_ms()) + 1;
            wait = wait < 0 ? MAX(left, 0) : MIN(wait, MAX(left, 0));
        }
        s32 r = poll(fds, (nfds_t)fd_count, wait);
        if (r < 0 && errno != EINTR)
        {
            break;
        }

        if (fds[1].revents)
        {
            bool resized = false, quit = false;
            bool cont = false;
            term_read_signals(&resized, &quit, &cont);
            if (cont)
            { // (stopped, by kill -STOP or -TSTP, and going again)
                term_continue();
                if (app.theme_on)
                {
                    term_set_colors(&app.theme); // (put back while it was stopped)
                }
                app_redraw_all();
                resized = true;
            }
            if (quit)
            {
                snprintf(app.exit_msg, sizeof app.exit_msg, "detached from %s", app.session_label);
                break;
            }
            if (resized)
            {
                term_size(&cols, &rows, &cw, &ch);
                app_resize(cols, rows, cw, ch);
            }
        }
        for (s32 i = first_async; i < fd_count; i++)
        {
            if (fds[i].revents)
            {
                async_readable(fds[i].fd);
            }
        }
        for (s32 i = 3; i < first_async; i++)
        {
            if (!fds[i].revents)
            {
                continue;
            }
            Pane *pane = app_pane_by_gen(gens[i]);
            if (pane)
            {
                app_pane_readable(pane);
            }
        }
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))
        {
            u8 buf[8192];
            s64 n = read(STDIN_FILENO, buf, sizeof buf);
            if (n > 0)
            {
                tui_input_at = time_now_ms();
                tui_on_stdin(buf, (u64)n);
            }
            else if (n == 0 || (errno != EINTR && errno != EAGAIN))
            {
                // the terminal went away (its window closed): leave, as a detach would,
                // rather than stay attached with nobody watching
                snprintf(app.exit_msg, sizeof app.exit_msg, "the terminal closed; detached");
                break;
            }
        }
        if (fds[2].fd >= 0 && fds[2].revents)
        {
            app_rex_readable();
        }
        if (app.pending_in.len && !app.in_paste && time_now_ms() >= tui_input_at + TUI_ESCAPE_MS)
        {
            tui_flush_pending_input();
        }
        timeout = app_tick();
        f64 now = time_now_ms();
        frame_waiting = now - last_frame_at < TUI_FRAME_MS;
        if (!frame_waiting && tui_draw(&held))
        {
            last_frame_at = now;
        }
        timeout = host_images_timeout(timeout);
    }
    app_leave();
    arena_release(poll_arena);
    buffer_clear(&tui_output);
    host_image_finish(&tui_output); // (the host forgets the images)
    if (tui_output.len)
    {
        term_write(tui_output.p, tui_output.len);
    }
    term_write("\x1b[23;0t", 7); // (the terminal's own title again)
    term_restore();
    if (app.exit_msg[0])
    {
        text_drop_controls(app.exit_msg); // (a session's name can hold escapes)
        printf("[%s]\n", app.exit_msg);
    }
    app_finish();
    buffer_free(&tui_output);
    return 0;
}
