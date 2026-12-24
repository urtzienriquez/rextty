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

// A request (msgpack) to Neovim over that socket, and the start of its reply (one this short comes whole), waited for.
// Its size, or 0 if none came in time.
static u64 nvim_ask(s32 pid, const u8 *request, u64 size, u8 *reply, u64 reply_size, s32 timeout_ms)
{
    char sock[600];
    s32 server;
    if (!nvim_socket(pid, sock, sizeof sock, &server))
    {
        return 0;
    }
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    if (strlen(sock) >= sizeof a.sun_path)
    {
        return 0;
    }
    memcpy(a.sun_path, sock, strlen(sock) + 1);
    s32 fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
    {
        return 0;
    }
    f64 end = time_now_ms() + timeout_ms;
    u64 sent = 0;
    s64 got = 0;
    bool failed = connect(fd, (struct sockaddr *)&a, sizeof a) && errno != EINPROGRESS && errno != EAGAIN;
    while (!failed && !got)
    {
        struct pollfd p = {fd, (s16)(sent < size ? POLLOUT : POLLIN), 0};
        s32 left = (s32)(end - time_now_ms());
        if (left <= 0)
        {
            break;
        }
        if (poll(&p, 1, left) <= 0)
        {
            continue;
        }
        bool sending = sent < size;
        s64 count = sending ? send(fd, request + sent, size - sent, MSG_NOSIGNAL) : recv(fd, reply, reply_size, 0);
        failed = count == 0 || (count < 0 && errno != EAGAIN && errno != EINTR);
        sent += sending && count > 0 ? (u64)count : 0;
        got = !sending && count > 0 ? count : 0;
    }
    close(fd);
    return (u64)got;
}

// nvim_get_mode, one of Neovim's "fast" calls: answered even while it waits at a prompt.
// [0, 1, "nvim_get_mode", []]: a request, its id, the method, no arguments
static const char nvim_mode_request[] = "\x94\x00\x01\xad"
                                        "nvim_get_mode"
                                        "\x90";

// It answers nothing else now: it is at a prompt (-- More --, a key half typed), or busy.
static bool nvim_waits(s32 pid, s32 timeout_ms)
{
    u8 got[512];
    u64 size = nvim_ask(pid, (const u8 *)nvim_mode_request, sizeof nvim_mode_request - 1, got, sizeof got, timeout_ms);
    return !size || !memmem(got, size,
                            "\xa8"
                            "blocking"
                            "\xc2",
                            10); // ("blocking": false)
}

// Neovim's mode ("n", "i", "t", "no"...). false if it doesn't answer in time.
static bool nvim_mode(s32 pid, char *mode, u64 n, s32 timeout_ms)
{
    u8 got[512];
    u64 size = nvim_ask(pid, (const u8 *)nvim_mode_request, sizeof nvim_mode_request - 1, got, sizeof got, timeout_ms);
    // the reply [1, 1, nil, {"mode": "n", "blocking": false}]: the (short) string after "mode"
    const u8 *at = size ? memmem(got, size, "\xa4mode", 5) : NULL;
    u64 start = at ? (u64)(at - got) + 6 : 0, length = at && start <= size ? got[start - 1] & 0x1f : 0;
    if (!length || (got[start - 1] & 0xe0) != 0xa0 || start + length > size)
    {
        return false;
    }
    snprintf(mode, n, "%.*s", (s32)length, (const char *)got + start);
    return true;
}

// the focused pane's Neovim, on this machine: its pid, or -1
static s32 nvim_focused_pid(void)
{
    if (!app.focused[0] || !address_is_local(&app.rex.address))
    {
        return -1;
    }
    Json *r = pane_block_method_sync(app.session_id, app.focused_buffer, "process", "{}", 1000);
    const Json *fg = json_get(r, "foreground");
    s32 pid = (s32)json_get_int(fg, "pid", -1, -1, INT32_MAX);
    bool is_nvim = !strncmp(json_get_str(fg, "name", ""), "nvim", 4);
    json_free(r);
    clear_error();
    return is_nvim ? pid : -1;
}

// The focused pane runs Neovim, in a mode of its own other than normal (its
// terminal, insert, visual, a command...): ctrl+\ ctrl+n is for it, to leave that.
static bool nvim_focused_busy(void)
{
    s32 pid = key_focused_runs_vim() ? nvim_focused_pid() : -1;
    char mode[32];
    if (pid <= 0 || !nvim_mode(pid, mode, sizeof mode, 150))
    {
        return false;
    }
    return mode[0] != 'n'; // (n, and no: operator pending, are normal mode)
}

// What Neovim runs to put its cursor on a cell of its screen, as a click does ('mouse' can be off): in the window
// there (of two, the one on top), on the line that begins last at or above the cell, and the last of its characters
// at or before it.
// clang-format off
static const char nvim_place_script[] =
    "local row, col = ...\n"
    "local mode, best, top = vim.fn.mode(), nil, -1\n"
    "if not mode:find('^[nvVsSiR\\22\\19]') then return end\n" // (a command, its terminal, a question)
    "for _, w in ipairs(vim.fn.getwininfo()) do\n"
    "  local config = vim.api.nvim_win_get_config(w.winid)\n"
    "  local y, x, z = row - w.winrow - (w.winbar or 0), col - w.wincol, config.zindex or 0\n"
    "  if w.tabnr == vim.fn.tabpagenr() and config.focusable ~= false and z > top\n"
    "     and y >= 0 and y < w.height and x >= 0 and x < w.width then\n"
    "    best, top = w, z\n"
    "  end\n"
    "end\n"
    "if not best then return end\n"
    "local win = best.winid\n"
    "vim.api.nvim_set_current_win(win)\n"
    "local line = best.topline\n"
    "for l = best.topline, math.min(best.botline, vim.fn.line('$')) do\n"
    "  local at = vim.fn.screenpos(win, l, 1).row\n"
    "  if at > 0 and at <= row then line = l end\n"
    "end\n"
    "local fold = vim.fn.foldclosed(line)\n"
    "line = fold > 0 and fold or line\n"
    "local text, view = vim.fn.getline(line), vim.fn.winsaveview()\n"
    "local hidden = (view.leftcol or 0) + (line == best.topline and view.skipcol or 0)\n"
    "local starts = vim.str_utf_pos(text)\n"
    "local low, high = 1, #starts\n" // (the characters are in order on the screen)
    "while low < high do\n"
    "  local middle = math.ceil((low + high) / 2)\n"
    "  local at = vim.fn.screenpos(win, line, starts[middle])\n"
    "  local before\n"
    "  if at.row == 0 then\n"
    "    before = vim.fn.virtcol({ line, starts[middle] }) <= hidden\n" // (scrolled out: to the left, or right)
    "  else\n"
    "    before = at.row < row or (at.row == row and at.col <= col)\n"
    "  end\n"
    "  if before then low = middle else high = middle - 1 end\n"
    "end\n"
    "local byte = (starts[low] or 1) - 1\n"
    "local last = low == #starts and vim.fn.screenpos(win, line, starts[low])\n"
    "if last and mode:find('^[iR]') and (row > last.row or col > last.endcol) then byte = #text end\n"
    "vim.api.nvim_win_set_cursor(win, { line, byte })\n";
// clang-format on

static bool nvim_place_cursor(s32 x, s32 y)
{
    s32 pid = nvim_focused_pid();
    if (pid <= 0)
    {
        return false;
    }
    // [0, 1, "nvim_exec_lua", [script, [row, column]]], both from 1
    u8 request[sizeof nvim_place_script + 64], reply[512];
    u64 script_size = sizeof nvim_place_script - 1, size = 0;
    static const char head[] = "\x94\x00\x01\xad"
                               "nvim_exec_lua"
                               "\x92\xda";
    memcpy(request, head, sizeof head - 1), size = sizeof head - 1;
    request[size++] = (u8)(script_size >> 8), request[size++] = (u8)script_size;
    memcpy(request + size, nvim_place_script, script_size), size += script_size;
    const u8 cell[] = {0x92, 0xcd, (u8)((y + 1) >> 8), (u8)(y + 1), 0xcd, (u8)((x + 1) >> 8), (u8)(x + 1)};
    memcpy(request + size, cell, sizeof cell), size += sizeof cell;
    // (the reply [1, 1, nil, nil]; an error is in the third)
    return nvim_ask(pid, request, size, reply, sizeof reply, 150) > 3 && reply[3] == 0xc0;
}
