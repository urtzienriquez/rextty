// Small helpers under everything: dying, checked allocation, logging, byte buffers, text, files, a detached
// process, time.

static _Noreturn void die(const char *fmt, ...)
{
    frontend_restore_terminal();
    va_list ap;
    va_start(ap, fmt);
    fputs("rextty: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static void *xmalloc(u64 n)
{
    void *p = malloc(n ? n : 1);
    if (!p)
    {
        die("out of memory");
    }
    return p;
}

static void *xrealloc(void *p, u64 n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q)
    {
        die("out of memory");
    }
    return q;
}

static FILE *log_file;
static bool log_opened;

static void log_message(const char *fmt, ...)
{
    if (!log_opened)
    {
        log_opened = true;
        const char *path = getenv("REXTTY_LOG");
        if (path && *path)
        {
            // (only the user may read it: it says what runs and where; programs rextty starts don't keep it)
            s32 fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
            log_file = fd >= 0 ? fdopen(fd, "a") : NULL;
        }
    }
    if (!log_file)
    {
        return;
    }
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    fprintf(log_file, "%02d:%02d:%02d.%03ld ", tm.tm_hour, tm.tm_min, tm.tm_sec, ts.tv_nsec / 1000000);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(log_file, fmt, ap);
    va_end(ap);
    fputc('\n', log_file);
    fflush(log_file);
}

static void buffer_reserve(Buffer *b, u64 extra)
{
    if (extra > SIZE_MAX - b->len - 1)
    {
        die("buffer too large");
    }
    u64 need = b->len + extra + 1;
    if (need <= b->cap)
    {
        return;
    }
    u64 cap = b->cap ? b->cap : 64;
    while (cap < need)
    {
        cap = cap > SIZE_MAX / 2 ? need : cap * 2;
    }
    if (b->arena)
    {
        u8 *grown = arena_push(b->arena, cap);
        if (b->len)
        {
            memcpy(grown, b->p, b->len);
        }
        b->p = grown;
    }
    else
    {
        b->p = xrealloc(b->p, cap);
    }
    b->cap = cap;
    b->p[b->len] = 0; // (always a string, even when empty)
}

static void buffer_append(Buffer *b, const void *data, u64 n)
{
    buffer_reserve(b, n);
    if (n)
    {
        memcpy(b->p + b->len, data, n);
    }
    b->len += n;
    b->p[b->len] = 0;
}

static void buffer_append_text(Buffer *b, const char *s)
{
    buffer_append(b, s, strlen(s));
}

static void buffer_append_byte(Buffer *b, char c)
{
    buffer_append(b, &c, 1);
}

static inline void buffer_append_base64(Buffer *b, const void *data, u64 size)
{
    u64 length = (size + 2) / 3 * 4;
    buffer_reserve(b, length); // (and the NUL EVP_EncodeBlock ends with)
    EVP_EncodeBlock((u8 *)b->p + b->len, data, (s32)size);
    b->len += length;
}

static void buffer_printf(Buffer *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    va_list again;
    va_copy(again, ap);
    u64 room = b->cap - b->len;
    s32 n = vsnprintf(b->p ? (char *)b->p + b->len : NULL, room, fmt, ap);
    va_end(ap);
    if (n >= 0 && (u64)n >= room)
    { // (it didn't fit)
        buffer_reserve(b, (u64)n);
        vsnprintf((char *)b->p + b->len, (u64)n + 1, fmt, again);
    }
    va_end(again);
    b->len += (u64)MAX(n, 0);
}

static void buffer_consume(Buffer *b, u64 n)
{
    if (n >= b->len)
    {
        b->len = 0;
    }
    else
    {
        memmove(b->p, b->p + n, b->len - n);
        b->len -= n;
    }
    if (b->p)
    {
        b->p[b->len] = 0;
    }
}

static void buffer_clear(Buffer *b)
{
    b->len = 0;
    if (b->p)
    {
        b->p[0] = 0;
    }
}

static void buffer_free(Buffer *b)
{
    if (!b->arena)
    {
        free(b->p);
    }
    *b = (Buffer){.arena = b->arena};
}

static f64 time_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1000.0 + (f64)ts.tv_nsec / 1e6;
}

static bool fd_wait(s32 fd, s32 events, f64 deadline)
{
    for (;;)
    {
        f64 left = deadline - time_now_ms();
        if (left <= 0)
        {
            return false;
        }
        struct pollfd pfd = {fd, (s16)events, 0};
        s32 ready = poll(&pfd, 1, (s32)left + 1);
        if (ready > 0 || (ready < 0 && errno != EINTR))
        {
            return ready > 0;
        }
    }
}

static bool random_fill(void *p, u64 n)
{
    u8 *q = p;
    while (n)
    {
        s64 r = getrandom(q, n, 0);
        if (r <= 0)
        {
            return false;
        }
        q += r;
        n -= (u64)r;
    }
    return true;
}

// a list of words separated by spaces or commas ("vim, nvim") has this whole word ("vim" isn't in "nvim")
static bool text_list_has(const char *list, const char *word)
{
    u64 n = strlen(word);
    for (const char *at = list; n && (at = strstr(at, word)); at++)
    {
        bool starts = at == list || at[-1] == ' ' || at[-1] == ',';
        bool ends = at[n] == 0 || at[n] == ' ' || at[n] == ',';
        if (starts && ends)
        {
            return true;
        }
    }
    return false;
}

static void copy_text(char *dst, u64 n, const char *src)
{
    if (!n)
    {
        return;
    }
    u64 length = src ? strnlen(src, n - 1) : 0;
    if (length)
    {
        memcpy(dst, src, length);
    }
    dst[length] = 0;
}

static s32 text_cut(const char *text, s32 max)
{
    s32 length = 0;
    while (text[length] && length < max)
    {
        length++;
    }
    while (length > 0 && text[length] && ((u8)text[length] & 0xC0) == 0x80)
    {
        length--;
    }
    return length;
}

// separator and word after the *used bytes of out (size bytes), cut at its end: *used counts what was cut too, so a
// full text stays full
static void text_append(char *out, u64 size, u64 *used, const char *separator, const char *word)
{
    u64 at = MIN(*used, size);
    *used += (u64)snprintf(out + at, size - at, "%s%s", separator, word);
}

// a codepoint in UTF-8 (out has room for 4): its length
static s32 utf8_encode(u32 cp, char *out)
{
    if (cp < 0x80)
    {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800)
    {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000)
    {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | (cp >> 6 & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | cp >> 18);
    out[1] = (char)(0x80 | (cp >> 12 & 0x3F));
    out[2] = (char)(0x80 | (cp >> 6 & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

// the bytes of a UTF-8 sequence, from its first byte
static s32 utf8_len(u8 c)
{
    return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
}

// one character; U+FFFD for a byte that doesn't start a valid one (it alone is used,
// so the next sequence survives), -1 if it needs more bytes. Never past U+10FFFF:
// that's where special keys live.
static s32 utf8_decode(const u8 *p, u64 n, s32 *len)
{
    *len = 1;
    if (p[0] < 0x80)
    {
        return p[0];
    }
    if (p[0] < 0xC2 || p[0] > 0xF4)
    {
        return 0xFFFD; // (a stray continuation byte, or never valid)
    }
    s32 length = p[0] < 0xE0 ? 2 : p[0] < 0xF0 ? 3 : 4;
    s32 cp = p[0] & (0x7F >> length);
    for (s32 i = 1; i < length; i++)
    {
        if ((u64)i >= n)
        {
            return -1;
        }
        if ((p[i] & 0xC0) != 0x80)
        {
            return 0xFFFD;
        }
        cp = cp << 6 | (p[i] & 0x3F);
    }
    static const s32 smallest[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < smallest[length] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
    {
        return 0xFFFD; // (overlong, surrogate)
    }
    *len = length;
    return cp;
}

// The UTF-8 character at c (its utf8_len bytes, none of them NUL) is a control (C0, DEL, or C1 as U+0080..U+009F)
// or not UTF-8: text that came from elsewhere (a title, a label, a message) must not carry one to the host
// terminal, which would run it. A bad sequence counts too: the host decodes "\xC2\x1b" as U+FFFD and an ESC, and a
// lenient one could take an overlong "\xE0\x80\x9B" as ESC.
static bool text_is_control(const char *c)
{
    u8 a = (u8)c[0], b = (u8)c[1];
    if (a < 0x20 || a == 0x7F || (a == 0xC2 && b >= 0x80 && b < 0xA0) || (a >= 0x80 && a < 0xC2) || a > 0xF4)
    {
        return true;
    }
    s32 length;
    utf8_decode((const u8 *)c, (u64)utf8_len(a), &length); // (overlong, a surrogate, past U+10FFFF: one byte)
    return length != utf8_len(a);
}

// Each control character in text (text_is_control) becomes '?', in place: text from elsewhere, made safe to print.
static void text_drop_controls(char *text)
{
    for (char *c = text; *c;)
    {
        s32 n = utf8_len((u8)*c);
        if ((s32)strnlen(c, (u64)n) < n || text_is_control(c))
        {
            *c++ = '?'; // (one byte at a time: what follows a bad lead byte is looked at again)
            continue;
        }
        c += n;
    }
}

// ---------------------------------------------------------------------------
// files

// rextty's data folder, ~/.local/share/rextty (or $XDG_DATA_HOME/rextty), and in it what (if not ""): in out.
// False without HOME.
static bool data_dir(const char *what, char *out, u64 n)
{
    const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    const char *slash = what[0] ? "/" : "";
    s32 length;
    if (data && data[0] == '/')
    {
        length = snprintf(out, n, "%s/rextty%s%s", data, slash, what); // (relative: ignored, as XDG says)
    }
    else if (home && *home)
    {
        length = snprintf(out, n, "%s/.local/share/rextty%s%s", home, slash, what);
    }
    else
    {
        return false;
    }
    return length >= 0 && (u64)length < n; // (cut short, it would be another folder)
}

// mkdir -p: the folders on the way only the user's, the last with mode
static void file_make_dirs(const char *path, mode_t mode)
{
    char folder[1024];
    snprintf(folder, sizeof folder, "%s", path);
    for (char *c = folder + 1; *c; c++)
    {
        if (*c == '/')
        {
            *c = 0, mkdir(folder, 0700), *c = '/';
        }
    }
    mkdir(folder, mode);
}

// path holds data (made, or emptied first; not through a link, and only the user may read it)
static bool file_write(const char *path, const void *data, u64 len)
{
    s32 fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
    {
        return false;
    }
    const char *p = data;
    while (len)
    {
        s64 w = write(fd, p, len);
        if (w < 0 && errno == EINTR)
        {
            continue;
        }
        if (w <= 0)
        {
            close(fd);
            return false;
        }
        p += w, len -= (u64)w;
    }
    return close(fd) == 0;
}

static bool host_is_here(const char *host, u64 length)
{
    char name[256] = "";
    gethostname(name, sizeof name - 1);
    return !length || (length == strlen("localhost") && !strncasecmp(host, "localhost", length)) ||
           (length == strlen(name) && !strncasecmp(host, name, length));
}

// Waits until no other rextty holds path (by path.lock), and holds it until the fd is closed: for a file that is read,
// changed and written again, else one's change is lost. -1 if it can't be made (go on without).
static s32 file_lock(const char *path)
{
    char lock[1100];
    snprintf(lock, sizeof lock, "%s.lock", path);
    s32 fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0)
    {
        flock(fd, LOCK_EX);
    }
    return fd;
}

// a file's bytes, NUL-ended, in the arena (NULL if it can't be read)
static char *file_read(Arena *arena, const char *path, u64 *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        return NULL;
    }
    Buffer b = {.arena = arena};
    buffer_reserve(&b, 0);
    char chunk[65536];
    u64 got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
    {
        buffer_append(&b, chunk, got);
    }
    bool failed = ferror(f); // (a folder opens, but can't be read)
    fclose(f);
    if (failed)
    {
        return NULL;
    }
    if (len)
    {
        *len = b.len;
    }
    return (char *)b.p;
}

// A file of rextty's in its data folder (~/.local/share/rextty), written when missing or different from contents:
// its path in out. False if it can't be written.
static bool data_file_write(const char *name, const char *contents, u64 size, char *out, u64 n)
{
    char dir[512];
    if (!data_dir("", dir, sizeof dir))
    {
        return false;
    }
    s32 length = snprintf(out, n, "%s/%s", dir, name);
    if (length < 0 || (u64)length >= n)
    {
        return false;
    }
    ArenaTemp scratch = scratch_begin(NULL);
    u64 have_size = 0;
    const char *have = file_read(scratch.arena, out, &have_size);
    bool ok = true;
    if (!have || have_size != size || memcmp(have, contents, size))
    {
        char parent[600]; // (the file's folder: the data folder, or one in it, zsh/)
        snprintf(parent, sizeof parent, "%.599s", out);
        *strrchr(parent, '/') = 0;
        file_make_dirs(parent, 0700);
        char tmp[620];
        snprintf(tmp, sizeof tmp, "%.600s.%d", out, (s32)getpid());    // (two rextty's at once: each its own)
        ok = file_write(tmp, contents, size) && rename(tmp, out) == 0; // (whole, or not at all)
        if (!ok)
        {
            unlink(tmp);
        }
    }
    scratch_end(scratch);
    return ok;
}

// In a child: run argv in a session of its own (a ctrl-c or a hang-up in rextty's terminal doesn't reach it), with
// /dev/null for its input and output and none of rextty's files (its log, its sockets). Never returns.
static _Noreturn void process_exec_quiet(const char *const *argv)
{
    setsid();
    s32 fd = open("/dev/null", O_RDWR);
    if (fd >= 0)
    {
        dup2(fd, 0), dup2(fd, 1), dup2(fd, 2);
    }
    close_range(3, ~0u, 0);
    signal(SIGPIPE, SIG_DFL); // (rextty ignores it, and that would go on in the program)
    execvp(argv[0], (char *const *)argv);
    _exit(127);
}

// Run a program on its own, its output to /dev/null: a grandchild, so nobody has to wait for it. False if it
// couldn't be started (a program that isn't installed is only seen by the grandchild).
static bool process_spawn_detached(const char *const *argv)
{
    pid_t pid = fork();
    if (pid < 0)
    {
        return false;
    }
    if (pid == 0)
    {
        if (fork() == 0)
        {
            process_exec_quiet(argv);
        }
        _exit(0);
    }
    waitpid(pid, NULL, 0);
    return true;
}
