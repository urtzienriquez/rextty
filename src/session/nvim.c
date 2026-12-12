// Neovim, as seen from outside: its RPC socket (from its pid), and its mode,
// asked over that socket. And small /proc helpers they (and saved.c) share.

// /proc/PID/... as text; false if it can't be read
static bool proc_read(s32 pid, const char *what, char *out, u64 n, u64 *len)
{
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/%s", pid, what);
    s32 fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
    {
        return false;
    }
    s64 r = read(fd, out, n - 1);
    close(fd);
    if (r < 0)
    {
        return false;
    }
    out[r] = 0;
    if (len)
    {
        *len = (u64)r;
    }
    return true;
}

// the process is still the one Rex named (pids get reused)
static bool proc_is(s32 pid, const char *name)
{
    char comm[64];
    if (!proc_read(pid, "comm", comm, sizeof comm, NULL))
    {
        return false;
    }
    comm[strcspn(comm, "\n")] = 0;
    return !strncmp(comm, name, 15);
}

// Neovim's server socket: the --embed child of the nvim you see, or that one
static bool nvim_socket(s32 pid, char *sock, u64 n, s32 *server)
{
    const char *run = getenv("XDG_RUNTIME_DIR");
    char kids[4096];
    s32 cands[17] = {pid}, nc = 1;
    char what[64];
    snprintf(what, sizeof what, "task/%d/children", pid);
    if (proc_read(pid, what, kids, sizeof kids, NULL))
    {
        for (char *p = kids; *p && nc < (s32)array_count(cands);)
        {
            char *end;
            s64 k = strtol(p, &end, 10);
            if (end == p)
            {
                break;
            }
            cands[nc++] = (s32)k;
            p = end;
            while (*p == ' ')
            {
                p++;
            }
        }
    }
    for (s32 i = 0; i < nc; i++)
    {
        struct stat st;
        if (!run || !*run)
        {
            return false; // (no runtime directory: no socket we can trust)
        }
        snprintf(sock, n, "%s/nvim.%d.0", run, cands[i]);
        if (!lstat(sock, &st) && S_ISSOCK(st.st_mode) && st.st_uid == getuid() && proc_is(cands[i], "nvim"))
        {
            *server = cands[i];
            return true;
        }
    }
    return false;
}

// Neovim's mode ("n", "i", "t", "no"...), from nvim_get_mode: one of its "fast"
// calls, answered even while it waits at a prompt. false if it doesn't answer in time.
static bool nvim_mode(s32 pid, char *mode, u64 n, s32 timeout_ms)
{
    char sock[600];
    s32 server;
    if (!nvim_socket(pid, sock, sizeof sock, &server))
    {
        return false;
    }
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    if (strlen(sock) >= sizeof a.sun_path)
    {
        return false;
    }
    memcpy(a.sun_path, sock, strlen(sock) + 1);
    s32 fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
    {
        return false;
    }
    bool ok = false;
    f64 end = time_now_ms() + timeout_ms;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS && errno != EAGAIN)
    {
        goto done;
    }
    // msgpack [0, 1, "nvim_get_mode", []]: a request, its id, the method, no arguments
    static const char req[] = "\x94\x00\x01\xad"
                              "nvim_get_mode"
                              "\x90";
    u64 sent = 0;
    u8 got[512];
    u64 len = 0;
    while (time_now_ms() < end)
    {
        struct pollfd p = {fd, (s16)(sent < sizeof req - 1 ? POLLOUT : POLLIN), 0};
        s32 left = (s32)(end - time_now_ms());
        if (poll(&p, 1, left > 0 ? left : 0) <= 0)
        {
            continue;
        }
        if (sent < sizeof req - 1)
        {
            s64 w = send(fd, req + sent, sizeof req - 1 - sent, MSG_NOSIGNAL);
            if (w < 0 && errno != EAGAIN && errno != EINTR)
            {
                goto done;
            }
            if (w > 0)
            {
                sent += (u64)w;
            }
            continue;
        }
        s64 r = recv(fd, got + len, sizeof got - len, 0);
        if (r < 0 && (errno == EAGAIN || errno == EINTR))
        {
            continue;
        }
        if (r <= 0)
        {
            goto done;
        }
        len += (u64)r;
        // the reply [1, 1, nil, {"mode": "n", "blocking": false}]: the string after "mode"
        for (u64 i = 0; i + 6 <= len; i++)
        {
            if (memcmp(got + i, "\xa4mode", 5) != 0)
            {
                continue;
            }
            u8 t = got[i + 5];
            if ((t & 0xe0) != 0xa0)
            {
                goto done; // (a short string, or something unexpected)
            }
            u64 sl = t & 0x1f;
            if (i + 6 + sl > len)
            {
                break; // (not all here yet)
            }
            snprintf(mode, n, "%.*s", (s32)sl, (const char *)got + i + 6);
            ok = true;
            goto done;
        }
        if (len == sizeof got)
        {
            goto done;
        }
    }
done:
    close(fd);
    return ok;
}

// The focused pane runs Neovim, in a mode of its own other than normal (its
// terminal, insert, visual, a command...): ctrl+\ ctrl+n is for it, to leave that.
static bool nvim_focused_busy(void)
{
    if (!key_focused_runs_vim() || !app.focused[0])
    {
        return false;
    }
    Buffer b = {0};
    buffer_append_text(&b, "{\"method\":\"process\",\"session_id\":");
    json_quote_str(&b, app.session_id);
    buffer_append_text(&b, ",\"block_id\":");
    json_quote_str(&b, app.focused);
    buffer_append_text(&b, ",\"args\":{}}");
    Json *r = rex_call_sync(&app.rex, "block.method", (char *)b.p, 1000);
    buffer_free(&b);
    const Json *fg = json_get(r, "foreground");
    s32 pid = (s32)json_get_int(fg, "pid", -1, -1, INT32_MAX);
    bool is_nvim = !strncmp(json_get_str(fg, "name", ""), "nvim", 4);
    json_free(r);
    char mode[32];
    if (pid <= 0 || !is_nvim || !nvim_mode(pid, mode, sizeof mode, 150))
    {
        return false;
    }
    return mode[0] != 'n'; // (n, and no: operator pending, are normal mode)
}
