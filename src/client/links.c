// Links: opening a URL or a file in the desktop's app for it (xdg-open), for :open, gx, a click and `rex open`.
// A path or a localhost link the programs in the panes name is valid here when the server is this machine's; on a
// server on another machine it names that machine, and is refused until rextty can forward it.

// %41 is A
static void link_decode(const char *text, char *out, u64 size)
{
    u64 used = 0;
    for (const char *c = text; *c && used + 1 < size; c++)
    {
        if (c[0] == '%' && isxdigit((u8)c[1]) && isxdigit((u8)c[2]))
        {
            char hex[3] = {c[1], c[2], 0};
            out[used++] = (char)strtol(hex, NULL, 16);
            c += 2;
        }
        else
        {
            out[used++] = *c;
        }
    }
    out[used] = 0;
}

// The whole path of the file a path or a file:// link names, its links followed, into path (PATH_MAX). xdg-open gets
// it, not the link, which it reads in its own way (as printf's format; a host as a folder): what is looked at here is
// what opens. False (and fail) if there is none.
static bool link_file_path(const char *url, char *path)
{
    char name[LINK_MAX_BYTES + 1];
    copy_text(name, sizeof name, url);
    if (url[0] != '/')
    {
        const char *start = url + strlen("file://");
        u64 host_length = strcspn(start, "/");
        start += host_is_here(start, host_length) ? host_length : 0;
        copy_text(name, sizeof name, start);
        name[strcspn(name, "?#")] = 0;
        char *end = strstr(name, "%00"); // (nothing after it would count)
        if (*start != '/' || end)
        {
            fail("open: not a file of this machine: %.200s", url);
            return false;
        }
        char encoded[LINK_MAX_BYTES + 1];
        copy_text(encoded, sizeof encoded, name);
        link_decode(encoded, name, sizeof name);
    }
    if (!realpath(name, path))
    {
        fail("open: no file %.200s", name);
        return false;
    }
    if (strchr(path, '\\') || !saved_typeable(path))
    { // (xdg-open's shell would read another name)
        fail("open: rextty can't open a file with \\ or control characters in its name");
        return false;
    }
    return true;
}

// A local file the desktop might run rather than show: an executable, or a kind of file whose usual app runs or
// installs it (a launcher, a Java archive, a Windows program under Wine, a package). A link can hide where it points
// (OSC 8 shows other text), so opening one must not start a program.
static bool link_opens_a_program(const char *path)
{
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode))
    {
        return false; // (a folder)
    }
    if (access(path, X_OK) == 0)
    {
        return true;
    }
    static const char *const runs[] = {".desktop",  ".jar",        ".exe",         ".msi", ".bat", ".cmd",  ".com",
                                       ".appimage", ".flatpakref", ".flatpakrepo", ".deb", ".rpm", ".run",  ".sh",
                                       ".bash",     ".py",         ".pyw",         ".pl",  ".rb",  ".jnlp", ".lnk",
                                       ".snap",     ".bin",        ".x86_64",      ".ps1", ".scr", ".cpl",  ".vbs",
                                       ".reg",      ".hta",        ".apk"};
    const char *dot = strrchr(path, '.');
    for (u64 i = 0; dot && !strchr(dot, '/') && i < array_count(runs); i++)
    {
        if (!strcasecmp(dot, runs[i]))
        {
            return true;
        }
    }
    // (the desktop looks at what is in a file too, whatever its name)
    char start[513] = "";
    s32 fd = open(path, O_RDONLY | O_CLOEXEC);
    s64 size = fd < 0 ? 0 : read(fd, start, sizeof start - 1);
    if (fd >= 0)
    {
        close(fd);
    }
    static const char *const program_starts[] = {"MZ",
                                                 "\x7f"
                                                 "ELF",
                                                 "#!",
                                                 "\xca\xfe\xba\xbe" /* Java */,
                                                 "!<arch>\ndebian",
                                                 "\xed\xab\xee\xdb" /* rpm */};
    for (u64 i = 0; size > 0 && i < array_count(program_starts); i++)
    {
        if (!strncmp(start, program_starts[i], strlen(program_starts[i])))
        {
            return true;
        }
    }
    return size > 0 && memmem(start, (u64)size, "[Desktop Entry]", 15); // (comments can come before it)
}

// a link to the machine the programs run on: a path, a file:// link, or a loopback address
static bool link_is_on_the_server(const char *url)
{
    if (url[0] == '/' || !strncasecmp(url, "file://", 7))
    {
        return true;
    }
    const char *host = !strncasecmp(url, "http://", 7) ? url + 7 : !strncasecmp(url, "https://", 8) ? url + 8 : NULL;
    if (!host)
    {
        return false;
    }
    static const char *const loopback[] = {"localhost", "127.", "[::1]", "0.0.0.0"};
    for (u64 i = 0; i < array_count(loopback); i++)
    {
        u64 length = strlen(loopback[i]);
        if (!strncasecmp(host, loopback[i], length) &&
            (loopback[i][length - 1] == '.' || strchr(":/?#", host[length]))) // ("localhost.example.com": no)
        {
            return true;
        }
    }
    return false;
}

static s32 link_open(const char *url)
{
    static const char *const schemes[] = {"http://", "https://", "mailto:", "file://"};
    if (!strncmp(url, HELP_LINK_SCHEME, strlen(HELP_LINK_SCHEME)))
    { // (a link in the help: gx and ctrl+click follow it there)
        return help_open(url + strlen(HELP_LINK_SCHEME));
    }
    u64 length = strlen(url);
    if (!length || length > LINK_MAX_BYTES)
    {
        fail("open: give a link (http, https, mailto or file) or a file's path");
        return -1;
    }
    for (u64 i = 0; i < length; i++)
    {
        if ((u8)url[i] < 0x20 || url[i] == 0x7f)
        {
            fail("open: a link has no control characters");
            return -1;
        }
    }
    if (!address_is_local(&app.rex.address) && link_is_on_the_server(url))
    {
        fail("open: %.200s is on the server's machine (%s): rextty can't bring it here yet", url,
             address_name(&app.rex.address));
        return -1;
    }
    bool known = url[0] == '/' && access(url, F_OK) == 0; // (a local file)
    for (u64 i = 0; i < array_count(schemes) && !known; i++)
    {
        known = strncasecmp(url, schemes[i], strlen(schemes[i])) == 0;
    }
    if (!known)
    {
        fail("open: %.80s: not a link (http, https, mailto or file) or a file here", url);
        return -1;
    }
    char decoded[LINK_MAX_BYTES + 1], path[PATH_MAX]; // (%61ttach is attach too)
    link_decode(url, decoded, sizeof decoded);
    if (!strncasecmp(url, "mailto:", 7) && strcasestr(decoded, "attach"))
    { // (some mail programs attach the file named by ?attach=: a link could send one of the user's)
        fail("open: rextty won't open a mail with an attachment: %.200s", url);
        return -1;
    }
    bool is_file = url[0] == '/' || !strncasecmp(url, "file://", 7);
    if (is_file && !link_file_path(url, path))
    {
        return -1;
    }
    if (is_file && link_opens_a_program(path))
    {
        fail("open: rextty won't open a program: %.200s", path);
        return -1;
    }
    const char *argv[] = {"xdg-open", is_file ? path : url, NULL};
    if (!process_spawn_detached(argv))
    {
        fail("open: couldn't start xdg-open");
        return -1;
    }
    return 0;
}

static s32 command_open(Args *a)
{
    const char *url = a->rest ? a->rest : "";
    while (*url == ' ')
    {
        url++;
    }
    return link_open(url);
}

// ---------------------------------------------------------------------------
// Links shown: underlined, the one under the window's pointer (as Ghostty: a program's link, OSC 8, always, text
// that reads as a link while ctrl is held; ctrl+click opens either) and the one under NORMAL mode's cursor (gx opens
// it). A program's link can say anything, so where it goes shows in a box at it, as Neovim's hover: under the
// pointer, or after K on the cursor's.

typedef struct
{
    u64 gen;  // the pane it is in (0: no link)
    s32 x, y; // the cell that is on it (the pointer's, the cursor's), in the pane's view
    PaneLinkSpan span;
    char url[LINK_MAX_BYTES + 1];
} LinkShown;

static struct
{
    LinkShown pointer, cursor;
    bool ctrl;       // held, for the pointer's: text that reads as a link counts too
    bool cursor_box; // K: the cursor's link in a box, until the cursor leaves it
    // the box drawn last: when another is wanted, what it covered is drawn again
    u64 box_gen;
    PaneLinkSpan box_span;
} links;

static bool link_span_same(const PaneLinkSpan *a, const PaneLinkSpan *b)
{
    return a->is_osc8 == b->is_osc8 && a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 && a->y1 == b->y1;
}

// a pane shows a link anew: draw it whole
static void link_redraw(u64 gen)
{
    Pane *pane = gen ? pane_by_gen(gen) : NULL;
    if (pane)
    {
        pane->dirty = pane->redraw = true;
    }
}

// the link at cell x, y of pane p's view into *shown (gen 0: none, or not one that counts: any_text, a URL in the
// text counts too); true if it changed
static bool link_find_into(LinkShown *shown, Pane *pane, s32 x, s32 y, bool any_text)
{
    ArenaTemp scratch = scratch_begin(NULL);
    char *url = arena_push(scratch.arena, LINK_MAX_BYTES + 1);
    PaneLinkSpan span = {0};
    bool found = pane && pane->term &&
                 pane_link_find(pane->term, GHOSTTY_POINT_TAG_VIEWPORT, x, y, url, LINK_MAX_BYTES + 1, &span) &&
                 (span.is_osc8 || any_text);
    u64 gen = found ? pane->gen : 0;
    bool changed = gen != shown->gen || (gen && (!link_span_same(&span, &shown->span) || strcmp(url, shown->url)));
    if (changed)
    {
        link_redraw(shown->gen);
        shown->gen = gen, shown->span = span;
        copy_text(shown->url, sizeof shown->url, gen ? url : "");
        link_redraw(gen);
    }
    if (pane)
    {
        shown->x = x, shown->y = y;
    }
    scratch_end(scratch);
    return changed;
}

static bool link_hover_at(s32 x, s32 y, bool ctrl)
{
    Pane *pane = x >= 0 && y >= 0 ? pane_at(x, y) : NULL;
    links.ctrl = ctrl;
    s32 view_x = pane ? x - pane->x : 0, view_y = pane ? y - pane->y : 0;
    if (pane)
    {
        viewport_from_window(pane, &view_x, &view_y);
    }
    link_find_into(&links.pointer, pane, view_x, view_y, ctrl);
    return links.pointer.gen != 0;
}

static bool link_box_at_cursor(void)
{
    u64 gen = 0;
    s32 x = 0, y = 0;
    Pane *pane = normal_cursor_in_view(&gen, &x, &y) ? pane_by_gen(gen) : NULL;
    link_find_into(&links.cursor, pane, x, y, true);
    if (!links.cursor.gen || !strncmp(links.cursor.url, HELP_LINK_SCHEME, strlen(HELP_LINK_SCHEME)))
    {
        return false; // (the help's own links: K looks up their word)
    }
    links.cursor_box = true;
    app.bar_dirty = true; // (a frame, with the box)
    return true;
}

// the link whose box shows: a program's link under the pointer, else the cursor's after K (NULL: none)
static const LinkShown *link_boxed(void)
{
    if (links.pointer.gen && links.pointer.span.is_osc8)
    {
        return &links.pointer;
    }
    return links.cursor_box && links.cursor.gen ? &links.cursor : NULL;
}

static void link_check(void)
{
    // the pointer's: the text under it may have moved
    Pane *pane = links.pointer.gen ? pane_by_gen(links.pointer.gen) : NULL;
    if (links.pointer.gen && !pane)
    {
        links.pointer.gen = 0;
    }
    else if (pane && pane->dirty)
    {
        link_find_into(&links.pointer, pane, links.pointer.x, links.pointer.y, links.ctrl);
    }
    // NORMAL's cursor: wherever it is now (a box from K goes when it leaves the link)
    u64 gen = 0;
    s32 x = 0, y = 0;
    Pane *at = normal_cursor_in_view(&gen, &x, &y) ? pane_by_gen(gen) : NULL;
    if (link_find_into(&links.cursor, at, x, y, true) || !links.cursor.gen)
    {
        links.cursor_box = false;
    }
    const LinkShown *boxed = link_boxed();
    u64 box_gen = boxed ? boxed->gen : 0;
    if (box_gen != links.box_gen || (box_gen && !link_span_same(&boxed->span, &links.box_span)))
    {
        app.layout_dirty = true; // (the box covers any pane: all of them again)
        links.box_gen = box_gen;
        links.box_span = boxed ? boxed->span : (PaneLinkSpan){0};
    }
}

// underline a link in pane p's view
static void link_underline(Pane *pane, const LinkShown *link)
{
    const PaneLinkSpan *span = &link->span;
    bool has_gaps = span->is_osc8 && span->y1 > span->y0;
    s32 first, last, columns = pane->view_row_count ? pane->view_columns : pane->w;
    viewport_visible(pane, &first, &last);
    for (s32 y = MAX(span->y0, first); y <= MIN(span->y1, last); y++)
    {
        s32 from = y == span->y0 ? span->x0 : 0, to = y == span->y1 ? span->x1 : columns - 1;
        for (s32 x = MAX(from, 0); x <= to && x < columns; x++)
        {
            s32 sx = x, sy = y;
            bool shown = viewport_to_window(pane, &sx, &sy) &&
                         (!has_gaps || pane_cell_has_uri(pane->term, GHOSTTY_POINT_TAG_VIEWPORT, x, y, link->url));
            sx += pane->x, sy += pane->y;
            if (shown && sx >= 0 && sy >= 0 && sx < app.scr.cols && sy < app.scr.rows)
            {
                ScreenCell *c = &app.scr.cur[(u64)sy * (u64)app.scr.cols + (u64)sx];
                c->attrs = (u16)((c->attrs & ~GHOSTTY_STYLE_UNDERLINE_MASK) |
                                 (GHOSTTY_SGR_UNDERLINE_SINGLE << GHOSTTY_STYLE_UNDERLINE_SHIFT));
            }
        }
    }
}

static void link_after_draw(Pane *pane)
{
    if (links.pointer.gen == pane->gen)
    {
        link_underline(pane, &links.pointer);
    }
    if (links.cursor.gen == pane->gen)
    {
        link_underline(pane, &links.cursor);
    }
}

#define LINK_BOX_LINES 4  // (of the address; a longer one ends in …)
#define LINK_BOX_WIDTH 72 // (columns of the address at most, as a hover's)
#define LINK_BOX_USER 24  // (of what is before an @, at most)

// The address as the box shows it, in ASCII, so that nothing in it can hide where it goes: other characters as %XX
// (some are as wide as none or two, turn the text around, or look like others), and a long user name before the host as
// ...
static void link_box_text(const char *url, char *out, u64 size)
{
    const char *scheme_end = strstr(url, "://"), *host = scheme_end ? scheme_end + 3 : url;
    const char *user_end = memrchr(host, '@', strcspn(host, "/?#\\"));
    bool cut = user_end && user_end - host > LINK_BOX_USER;
    u64 length = 0;
    for (const char *c = url; *c && length + 4 < size; c++)
    {
        if (cut && c == host)
        {
            length += (u64)snprintf(out + length, size - length, "...");
            c = user_end;
        }
        bool shown = (u8)*c > ' ' && (u8)*c < 0x7f;
        length += (u64)snprintf(out + length, size - length, shown ? "%c" : "%%%02X", (u8)*c);
    }
    out[length] = 0;
}

// that address in lines of width columns, at most LINK_BOX_WIDTH (a link has no spaces to break at: it breaks
// anywhere); how many
static s32 link_box_lines(const char *url, s32 width, char lines[][LINK_BOX_WIDTH + 4])
{
    s32 count = 0;
    for (; *url && count < LINK_BOX_LINES; count++)
    {
        url += snprintf(lines[count], (u64)width + 1, "%s", url) > width ? (u64)width : strlen(url);
    }
    if (*url)
    { // (cut: the last line, a full one, ends in …)
        snprintf(lines[count - 1] + width - 1, sizeof "…", "…");
    }
    return count;
}

static void link_box_draw(void)
{
    const LinkShown *shown = link_boxed();
    Pane *pane = shown ? pane_by_gen(shown->gen) : NULL;
    Screen *s = &app.scr;
    s32 width = MIN(LINK_BOX_WIDTH, s->cols - 4);
    if (!pane || width < 8)
    {
        return;
    }
    char lines[LINK_BOX_LINES][LINK_BOX_WIDTH + 4], url[sizeof shown->url * 3];
    link_box_text(shown->url, url, sizeof url);
    s32 count = link_box_lines(url, width, lines);
    s32 text_w = 0;
    for (s32 i = 0; i < count; i++)
    {
        text_w = MAX(text_w, screen_text_columns(lines[i]));
    }
    // a frame around the address with a space on each side, under the link (over it at the bottom of the screen)
    s32 w = text_w + 4, h = count + 2;
    s32 first_x = shown->span.x0, first_y = shown->span.y0, last_x = shown->span.x1, last_y = shown->span.y1;
    viewport_place(pane, &first_x, &first_y);
    viewport_place(pane, &last_x, &last_y);
    s32 x = MIN(MAX(pane->x + first_x, 0), MAX(s->cols - w, 0)), y = pane->y + last_y + 1;
    if (y + h > s->rows)
    {
        y = MAX(pane->y + first_y - h, 0);
    }
    const Options *o = &app.opt;
    u32 bg = o->c_bar_bg, border = o->c_border;
    screen_fill(s, x, y, w, h, o->c_message, bg);
    screen_frame(s, x, y, w, h, border, bg);
    for (s32 i = 0; i < count; i++)
    {
        screen_text(s, x + 2, y + 1 + i, text_w, lines[i], o->c_message, bg, 0);
    }
    s->cover_x = x, s->cover_y = y, s->cover_w = w, s->cover_h = h;
    if (app.overlay_count < (s32)array_count(app.overlays))
    { // (images aren't drawn there: one could show another address)
        app.overlays[app.overlay_count++] = (OverlayBox){x, y, w, h};
    }
}
