// Saved sessions: a session written to disk when you ask (:sessionsave NAME), and
// brought back from it whenever you like (:sessionrestore NAME), after you killed it or
// after a reboot. Rex keeps live sessions by itself; these are kept until you
// delete them, one directory each, in ~/.local/share/rextty/sessions:
//
//   session.json  its tabs, their splits and floats, and each pane's directory,
//                 label, and the program to start again
//   b<N>.vt       pane N's screen and scrollback (text and colours), shown again
//   nvim-<N>.vim  pane N's Neovim session (its files, windows and tabs)
//
// Programs come back started again, as they were where Rex or rextty can tell:
// the command Rex's Program Resume has for it; Claude Code on its conversation;
// Neovim from the session rextty had it write; anything else with its command
// line. (A process can't outlive a reboot, so they're started again, not kept.)

#define SAVED_VERSION 1
#define MAX_SCROLLBACK (64 << 20) // (Rex's own limit for a pane's history)

// a name is a directory: no '/', not hidden, printable
static bool saved_name_is_good(const char *name)
{
    u64 n = strlen(name);
    bool ok = n > 0 && n <= 100 && name[0] != '.' && name[0] != '-' && name[0] != ' ' && name[n - 1] != ' ';
    for (const char *c = name; ok && *c; c++)
    {
        if (*c == '/' || (u8)*c < 0x20 || *c == 0x7f)
        {
            ok = false;
        }
    }
    if (!ok)
    {
        fail("a saved session's name can't be empty, start with . or -, hold /, or start or end with a space");
    }
    return ok;
}

// a saved session's directory holds only our flat files
static void file_remove_dir(const char *dir)
{
    struct stat st;
    if (lstat(dir, &st) == 0 && S_ISLNK(st.st_mode))
    { // (a link put there by hand: the link goes, not what it points at)
        unlink(dir);
        return;
    }
    DIR *d = opendir(dir);
    if (!d)
    {
        return;
    }
    struct dirent *e;
    char path[1400];
    while ((e = readdir(d)))
    {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
        {
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        unlink(path); // (only files: unlink leaves a directory alone)
    }
    closedir(d);
    rmdir(dir);
}

static void file_sync(const char *path)
{
    s32 fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd >= 0)
    {
        fsync(fd);
        close(fd);
    }
}

// what a saved session's directory holds is on the disk, not only in memory (a save is often made before a reboot)
static void file_sync_dir(const char *dir)
{
    DIR *folder = opendir(dir);
    char path[1500];
    for (struct dirent *entry; folder && (entry = readdir(folder));)
    {
        if (entry->d_name[0] != '.')
        {
            snprintf(path, sizeof path, "%s/%s", dir, entry->d_name);
            file_sync(path);
        }
    }
    if (folder)
    {
        closedir(folder);
    }
    file_sync(dir);
}

// what a save that a crash cut short left: .NAME.saving-PID, of a rextty that no longer runs
static void saved_remove_unfinished(const char *dir)
{
    DIR *folder = opendir(dir);
    char path[1500];
    for (struct dirent *entry; folder && (entry = readdir(folder));)
    {
        const char *pid = entry->d_name[0] == '.' ? strrchr(entry->d_name, '-') : NULL;
        bool unfinished = pid && pid - entry->d_name > 7 && !strncmp(pid - 7, ".saving", 7) && atoi(pid + 1) > 1;
        bool aside = pid && pid - entry->d_name > 4 && !strncmp(pid - 4, ".old", 4) && atoi(pid + 1) > 1;
        if ((!unfinished && !aside) || !kill(atoi(pid + 1), 0) || errno != ESRCH)
        {
            continue;
        }
        snprintf(path, sizeof path, "%s/%s", dir, entry->d_name);
        if (aside)
        { // (rextty ended while this save stood aside for the one after it: back under its name, if that is free)
            char name[1500];
            snprintf(name, sizeof name, "%s/%.*s", dir, (s32)(pid - 4 - entry->d_name - 1), entry->d_name + 1);
            renameat2(AT_FDCWD, path, AT_FDCWD, name, RENAME_NOREPLACE);
        }
        else
        {
            file_remove_dir(path);
        }
    }
    if (folder)
    {
        closedir(folder);
    }
}

// ---------------------------------------------------------------------------
// talking to Rex and to programs

// A save or a restore runs while the window waits: all of it within one deadline, so
// a stuck Rex or Neovim holds the window seconds, not minutes.
static f64 saved_deadline;

static s32 saved_time_left(s32 want)
{
    if (!saved_deadline)
    {
        return want;
    }
    f64 left = saved_deadline - time_now_ms();
    return left <= 0 ? 0 : (s32)MIN((f64)want, left);
}

enum
{
    SAVED_BLOCK_MS = 3000 // (one buffer that doesn't answer leaves time for the others)
};

// what was asked wasn't answered in time, or came in part, or the server went: this save doesn't take the place of an
// earlier one
static bool saved_incomplete;

static Json *saved_block_sync(const char *sid, const char *bid, const char *method, const char *args)
{
    s32 t = saved_time_left(SAVED_BLOCK_MS);
    f64 asked_at = time_now_ms();
    Json *r = t > 0 ? pane_block_method_sync(sid, bid, method, args, t) : NULL;
    if (!r)
    { // (what it asks is something more to keep, never needed: an error here mustn't stand for the save's)
        LOG("save: %s of %s: %s", method, bid, t > 0 ? error_message() : "out of time");
        clear_error();
        saved_incomplete = saved_incomplete || time_now_ms() - asked_at >= t || app.rex.ws.closed;
    }
    return r;
}

// runs argv, its output (up to n-1 bytes) in out; false if it fails or takes
// longer than timeout_ms (a Neovim waiting at a prompt doesn't answer)
static bool proc_run_capture(char *const argv[], s32 timeout_ms, char *out, u64 n)
{
    timeout_ms = saved_time_left(timeout_ms);
    out[0] = 0;
    if (timeout_ms <= 0)
    {
        return false;
    }
    s32 fds[2];
    if (pipe2(fds, O_CLOEXEC))
    {
        return false;
    }
    pid_t pid = fork();
    if (pid < 0)
    {
        close(fds[0]), close(fds[1]);
        return false;
    }
    if (pid == 0)
    {
        s32 null = open("/dev/null", O_RDWR);
        if (null >= 0)
        {
            dup2(null, 0), dup2(null, 2);
        }
        dup2(fds[1], 1);
        close_range(3, ~0u, 0);
        execv(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    u64 len = 0;
    f64 end = time_now_ms() + timeout_ms;
    bool timed_out = false;
    for (;;)
    {
        s32 left = (s32)(end - time_now_ms());
        if (left <= 0)
        {
            timed_out = true;
            break;
        }
        struct pollfd p = {fds[0], POLLIN, 0};
        s32 k = poll(&p, 1, left);
        if (k < 0 && errno == EINTR)
        {
            continue;
        }
        if (k <= 0)
        {
            timed_out = k == 0;
            break;
        }
        char tmp[4096];
        s64 r = read(fds[0], tmp, sizeof tmp);
        if (r <= 0)
        {
            break;
        }
        u64 take = MIN((u64)r, n - 1 - len);
        memcpy(out + len, tmp, take);
        len += take;
    }
    close(fds[0]);
    if (timed_out)
    {
        kill(pid, SIGKILL);
    }
    s32 status = 0;
    for (;;)
    { // (its output closed, or poll failed: it gets until the deadline to exit)
        pid_t w = waitpid(pid, &status, timed_out ? 0 : WNOHANG);
        if (w == pid || (w < 0 && errno != EINTR))
        {
            break;
        }
        if (w == 0 && time_now_ms() >= end)
        {
            kill(pid, SIGKILL), timed_out = true;
        }
        else if (w == 0)
        {
            usleep(5000);
        }
    }
    out[len] = 0;
    return !timed_out && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// a variable of a process's environment (as it started), into out; false if it has none or it can't be read
static bool proc_environment_value(s32 pid, const char *name, char *out, u64 n)
{
    enum
    {
        MAX_ENVIRONMENT = 256 << 10
    };
    ArenaTemp scratch = scratch_begin(NULL);
    char *environment = arena_push(scratch.arena, MAX_ENVIRONMENT);
    u64 size = 0, name_size = strlen(name);
    bool found = false;
    if (proc_read(pid, "environ", environment, MAX_ENVIRONMENT, &size))
    {
        for (u64 i = 0; i < size && !found; i += strlen(environment + i) + 1) // (NUL-separated NAME=value)
        {
            const char *entry = environment + i;
            if (!strncmp(entry, name, name_size) && entry[name_size] == '=')
            {
                found = snprintf(out, n, "%s", entry + name_size + 1) < (s32)n;
            }
        }
    }
    scratch_end(scratch);
    return found;
}

// a process's fields from /proc/PID/stat, by number (5 pgrp, 8 tpgid); -1 if unknown
static s64 proc_stat_field(s32 pid, s32 field)
{
    char st[1024];
    if (!proc_read(pid, "stat", st, sizeof st, NULL))
    {
        return -1;
    }
    const char *p = strrchr(st, ')'); // (the name may hold spaces)
    if (!p)
    {
        return -1;
    }
    for (s32 f = 2; f < field && *p; p++)
    {
        if (*p == ' ')
        {
            f++;
        }
    }
    s64 v;
    return sscanf(p, "%" SCNd64, &v) == 1 ? v : -1;
}

// when the process started, in seconds since the epoch
static f64 proc_started(s32 pid)
{
    s64 start = proc_stat_field(pid, 22);
    if (start < 0)
    {
        return 0;
    }
    FILE *f = fopen("/proc/stat", "r");
    if (!f)
    {
        return 0;
    }
    char buf[4096];
    s64 btime = 0;
    while (fgets(buf, sizeof buf, f))
    {
        if (sscanf(buf, "btime %" SCNd64, &btime) == 1)
        {
            break;
        }
    }
    fclose(f);
    return btime ? (f64)btime + (f64)start / (f64)sysconf(_SC_CLK_TCK) : 0;
}

// a word for the shell: 'quoted' unless it doesn't need it
static void shell_quote(Buffer *b, const char *s)
{
    bool plain = *s != 0 && *s != '='; // (zsh: =cmd is a path)
    for (const char *c = s; *c && plain; c++)
    {
        if (!isalnum((u8)*c) && !strchr("@%+=:,./_-", *c))
        {
            plain = false;
        }
    }
    if (plain)
    {
        buffer_append_text(b, s);
        return;
    }
    buffer_append_byte(b, '\'');
    for (const char *c = s; *c; c++)
    {
        if (*c == '\'')
        {
            buffer_append_text(b, "'\\''");
        }
        else
        {
            buffer_append_byte(b, *c);
        }
    }
    buffer_append_byte(b, '\'');
}

// a command can be typed at a prompt: one line, no control characters
static bool saved_typeable(const char *s)
{
    for (; *s; s++)
    {
        if ((u8)*s < 0x20 || *s == 0x7f)
        {
            return false;
        }
    }
    return true;
}
