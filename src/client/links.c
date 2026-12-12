// Links: opening a URL or a file in the desktop's app for it (xdg-open), for :open, gx, a click and `rex open`.
// A path or a localhost link the programs in the panes name is valid here when the server is this machine's; on a
// server on another machine it names that machine, and is refused until rextty can forward it.

// A local file the desktop might run rather than show: an executable, or a kind of file whose usual app runs or
// installs it (a launcher, a Java archive, a Windows program under Wine, a package). A link can hide where it points
// (OSC 8 shows other text), so opening one must not start a program.
static bool link_opens_a_program(const char *url)
{
    char path[LINK_MAX_BYTES + 1];
    u64 k = 0;
    if (!strncasecmp(url, "file://", 7))
    {
        const char *p = strchr(url + 7, '/'); // (past the host: "file:///x", "file://localhost/x")
        for (; p && *p && *p != '?' && *p != '#' && k + 1 < sizeof path; p++) // (xdg-open drops both)
        {                                                                     // (%41 is A)
            if (p[0] == '%' && isxdigit((u8)p[1]) && isxdigit((u8)p[2]))
            {
                char hex[3] = {p[1], p[2], 0};
                path[k++] = (char)strtol(hex, NULL, 16);
                p += 2;
            }
            else
            {
                path[k++] = *p;
            }
        }
    }
    else if (url[0] == '/')
    {
        k = (u64)snprintf(path, sizeof path, "%s", url);
    }
    path[MIN(k, sizeof path - 1)] = 0;
    struct stat st;
    if (!path[0] || stat(path, &st) || !S_ISREG(st.st_mode))
    {
        return false; // (a folder, or nothing there: xdg-open says so)
    }
    if (access(path, X_OK) == 0)
    {
        return true;
    }
    static const char *const runs[] = {".desktop", ".jar",      ".exe",        ".msi",         ".bat",    ".cmd",
                                       ".com",     ".appimage", ".flatpakref", ".flatpakrepo", ".deb",    ".rpm",
                                       ".run",     ".sh",       ".bash",       ".py",          ".pl",     ".rb",
                                       ".jnlp",    ".lnk",      ".snap",       ".bin",         ".x86_64", ".ps1"};
    const char *dot = strrchr(path, '.');
    for (u64 i = 0; dot && !strchr(dot, '/') && i < array_count(runs); i++)
    {
        if (!strcasecmp(dot, runs[i]))
        {
            return true;
        }
    }
    return false;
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
        bool whole = loopback[i][length - 1] == '.' || strchr(":/?#", host[length]); // ("localhost.example.com": no)
        if (!strncasecmp(host, loopback[i], length) && whole)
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
    char decoded[LINK_MAX_BYTES + 1]; // (%61ttach is attach too)
    u64 k = 0;
    for (const char *c = url; *c && k + 1 < sizeof decoded; c++)
    {
        if (c[0] == '%' && isxdigit((u8)c[1]) && isxdigit((u8)c[2]))
        {
            char hex[3] = {c[1], c[2], 0};
            decoded[k++] = (char)strtol(hex, NULL, 16);
            c += 2;
        }
        else
        {
            decoded[k++] = *c;
        }
    }
    decoded[k] = 0;
    if (!strncasecmp(url, "mailto:", 7) && strcasestr(decoded, "attach"))
    { // (some mail programs attach the file named by ?attach=: a link could send one of the user's)
        fail("open: rextty won't open a mail with an attachment: %.200s", url);
        return -1;
    }
    if (link_opens_a_program(url))
    {
        fail("open: rextty won't open a program: %.200s", url);
        return -1;
    }
    const char *argv[] = {"xdg-open", url, NULL};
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
