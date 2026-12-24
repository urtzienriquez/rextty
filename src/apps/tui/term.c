// The host terminal: raw mode, the alternate screen, its size, signals, and restoring it on every way out.

static struct termios saved;
static bool term_active;
static s32 term_signal_pipe[2] = {-1, -1};
static HostModes term_modes;

static void term_on_signal(s32 sig)
{
    s32 e = errno;
    char c = (char)sig;
    if (write(term_signal_pipe[1], &c, 1) < 0)
    {
    } // (full pipe: one is enough)
    errno = e;
}

static const char term_enter_sequence[] = "\x1b[?1049h\x1b[?7l\x1b[H\x1b[2J";
static const char term_leave_sequence[] =
    "\x1b[?1002l\x1b[?1006l\x1b[<u\x1b[?1l\x1b>\x1b[?2004l\x1b[?1004l\x1b[?2031l\x1b[0m\x1b[0 q\x1b[?25h\x1b[?7h"
    "\x1b[?1049l";

// the host's colours put back (its palette, foreground, background, cursor, selection), when a theme changed them
static const char term_colors_reset[] =
    "\x1b]104\x1b\\\x1b]110\x1b\\\x1b]111\x1b\\\x1b]112\x1b\\\x1b]117\x1b\\\x1b]119\x1b\\";
static volatile bool term_colors_changed; // (read in the signal handler too)

static void term_raw_mode(void)
{
    struct termios raw = saved;
    cfmakeraw(&raw);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}

// kill -TSTP (ctrl-z can't make one: the tty is raw): the shell gets its terminal back as
// it was, and we stop; on SIGCONT the screen comes back. (SIGSTOP can't be caught: then
// only SIGCONT, after it, puts things right.)
static void term_on_tstp(s32 sig)
{
    s32 e = errno;
    if (term_colors_changed && write(STDOUT_FILENO, term_colors_reset, sizeof term_colors_reset - 1) < 0)
    {
    }
    if (write(STDOUT_FILENO, term_leave_sequence, sizeof term_leave_sequence - 1) < 0)
    {
    }
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved);
    signal(SIGTSTP, SIG_DFL);
    sigset_t set; // (blocked while this handler runs: raised, it would only wait, and come back)
    sigemptyset(&set);
    sigaddset(&set, SIGTSTP);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    raise(SIGTSTP); // (stopped here until SIGCONT; or not at all, in an orphaned process group)
    sigprocmask(SIG_BLOCK, &set, NULL);
    struct sigaction sa = {0};
    sa.sa_handler = term_on_tstp;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTSTP, &sa, NULL);
    term_on_signal(SIGCONT); // (going again either way: raw, and all redrawn)
    errno = e;
}

#ifndef __SANITIZE_ADDRESS__
static void term_on_fatal(s32 sig)
{
    term_restore();
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

static s32 term_write(const void *data, u64 n)
{
    const char *p = data;
    while (n)
    {
        s64 w = write(STDOUT_FILENO, p, n);
        if (w < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            if (errno == EAGAIN)
            {
                struct pollfd pfd = {STDOUT_FILENO, POLLOUT, 0};
                poll(&pfd, 1, 1000);
                continue;
            }
            return -1;
        }
        p += w;
        n -= (u64)w;
    }
    return 0;
}

static s32 term_setup(void)
{
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO))
    {
        return -1;
    }
    if (tcgetattr(STDIN_FILENO, &saved))
    {
        return -1;
    }
    struct termios raw = saved;
    cfmakeraw(&raw);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw))
    {
        return -1;
    }
    term_active = true;

    if (pipe2(term_signal_pipe, O_CLOEXEC | O_NONBLOCK))
    {
        die("pipe: %s", strerror(errno));
    }
    struct sigaction sa = {0};
    sa.sa_handler = term_on_signal;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGWINCH, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGCONT, &sa, NULL); // (back from a stop: raw again, all redrawn)
    struct sigaction ta = {0};
    ta.sa_handler = term_on_tstp;
    sigemptyset(&ta.sa_mask);
    sigaction(SIGTSTP, &ta, NULL);
    struct sigaction ca = sa;
    ca.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &ca, NULL);
    signal(SIGPIPE, SIG_IGN);
#ifdef __SANITIZE_ADDRESS__
    __asan_set_death_callback(term_restore); // (its own handlers say what went wrong)
#else
    static u8 stack[64 * 1024]; // (a stack that ran over has no room for the handler)
    stack_t apart = {.ss_sp = stack, .ss_size = sizeof stack};
    sigaltstack(&apart, NULL);
    struct sigaction fa = {0};
    fa.sa_handler = term_on_fatal;
    fa.sa_flags = SA_ONSTACK;
    sigemptyset(&fa.sa_mask);
    sigaction(SIGSEGV, &fa, NULL);
    sigaction(SIGABRT, &fa, NULL);
    sigaction(SIGBUS, &fa, NULL);
    sigaction(SIGFPE, &fa, NULL);
    sigaction(SIGILL, &fa, NULL);
    sigaction(SIGTRAP, &fa, NULL);
    sigaction(SIGSYS, &fa, NULL);
    sigaction(SIGQUIT, &fa, NULL); // (ctrl+\ never sends it: the terminal is raw. kill -QUIT does)
#endif

    // alternate screen, clear, no autowrap (the last column is drawn too)
    term_write(term_enter_sequence, sizeof term_enter_sequence - 1);
    return 0;
}

static void term_restore(void)
{
    if (!term_active)
    {
        return;
    }
    term_active = false;
    // undo every mode we may have set, reset style and cursor, leave alt screen
    if (term_colors_changed)
    {
        term_write(term_colors_reset, sizeof term_colors_reset - 1);
    }
    term_write(term_leave_sequence, sizeof term_leave_sequence - 1);
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved);
}

static void term_size(s32 *cols, s32 *rows, s32 *cell_w, s32 *cell_h)
{
    struct winsize ws = {0};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) || !ws.ws_col || !ws.ws_row)
    {
        ws.ws_col = 80;
        ws.ws_row = 24;
    }
    *cols = ws.ws_col;
    *rows = ws.ws_row;
    *cell_w = ws.ws_xpixel ? ws.ws_xpixel / ws.ws_col : 0;
    *cell_h = ws.ws_ypixel ? ws.ws_ypixel / ws.ws_row : 0;
}

static s32 term_signal_fd(void)
{
    return term_signal_pipe[0];
}

static void term_read_signals(bool *resized, bool *quit, bool *cont)
{
    char buf[64];
    s64 n;
    while ((n = read(term_signal_pipe[0], buf, sizeof buf)) > 0)
    {
        for (s64 i = 0; i < n; i++)
        {
            if (buf[i] == SIGWINCH)
            {
                *resized = true;
            }
            else if (buf[i] == SIGCONT)
            {
                *cont = true;
            }
            else if (buf[i] != SIGCHLD) // (a child ended: only to wake up)
            {
                *quit = true;
            }
        }
    }
}

static void term_set_modes(Buffer *out, const HostModes *m)
{
    if (m->cursor_keys != term_modes.cursor_keys)
    {
        buffer_append_text(out, m->cursor_keys ? "\x1b[?1h" : "\x1b[?1l");
    }
    if (m->keypad != term_modes.keypad)
    {
        buffer_append_text(out, m->keypad ? "\x1b=" : "\x1b>");
    }
    if (m->bracketed_paste != term_modes.bracketed_paste)
    {
        buffer_append_text(out, m->bracketed_paste ? "\x1b[?2004h" : "\x1b[?2004l");
    }
    if (m->focus_events != term_modes.focus_events)
    {
        buffer_append_text(out, m->focus_events ? "\x1b[?1004h" : "\x1b[?1004l");
    }
    if (m->kitty_flags != term_modes.kitty_flags)
    {
        buffer_printf(out, "\x1b[=%uu", m->kitty_flags);
    }
    if (m->mouse != term_modes.mouse)
    {
        buffer_append_text(out, m->mouse ? "\x1b[?1002h\x1b[?1006h" : "\x1b[?1002l\x1b[?1006l");
    }
    term_modes = *m;
}

static void term_set_colors(const Theme *theme)
{
    if (!theme)
    {
        if (term_colors_changed)
        {
            term_write(term_colors_reset, sizeof term_colors_reset - 1);
        }
        term_colors_changed = false;
        return;
    }
    Buffer b = {0};
    buffer_append_text(&b, "\x1b]4");
    for (s32 i = 0; i < 256; i++)
    {
        buffer_printf(&b, ";%d;rgb:%02x/%02x/%02x", i, theme->palette[i].r, theme->palette[i].g, theme->palette[i].b);
    }
    buffer_append_text(&b, "\x1b\\");
    const GhosttyColorRgb *special[] = {&theme->foreground, &theme->background, &theme->cursor,
                                        &theme->selection_background,
                                        theme->has_selection_foreground ? &theme->selection_foreground : NULL};
    static const s32 codes[] = {10, 11, 12, 17, 19};
    for (u64 i = 0; i < array_count(codes); i++)
    {
        if (special[i])
        {
            buffer_printf(&b, "\x1b]%d;rgb:%02x/%02x/%02x\x1b\\", codes[i], special[i]->r, special[i]->g,
                          special[i]->b);
        }
    }
    term_colors_changed = true;
    term_write(b.p, b.len);
    buffer_free(&b);
}

// back from a stop: raw, the alternate screen, and every mode sent again
static void term_continue(void)
{
    if (!term_active)
    {
        return;
    }
    term_raw_mode();
    term_write(term_enter_sequence, sizeof term_enter_sequence - 1);
    memset(&term_modes, 0, sizeof term_modes);
    // (from zero: what term_set_modes sends; and light/dark news again)
    static const char off[] = "\x1b[?1002l\x1b[?1006l\x1b[?2004l\x1b[?1004l\x1b[?2031h";
    term_write(off, sizeof off - 1);
}
