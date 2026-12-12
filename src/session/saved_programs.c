// What a pane runs, and how to start it again: Claude Code on its conversation, Neovim from its session, Rex's Program
// Resume, and anything else typed at the prompt.

static void saved_add_program(SaveContext *c, const char *name)
{
    if (text_list_has(c->programs, name))
    {
        return;
    }
    u64 l = strlen(c->programs);
    snprintf(c->programs + l, sizeof c->programs - l, "%s%s", l ? ", " : "", name);
}

// (fmt holds one %s, for arg)
static void saved_add_warning(SaveContext *c, const char *fmt, const char *arg)
{
    u64 l = strlen(c->warn);
    if (l)
    {
        snprintf(c->warn + l, sizeof c->warn - l, "; "), l = strlen(c->warn);
    }
    const char *at = strstr(fmt, "%s");
    if (!at)
    {
        at = fmt + strlen(fmt), arg = "";
    }
    snprintf(c->warn + l, sizeof c->warn - l, "%.*s%s%s", (s32)(at - fmt), fmt, arg, *at ? at + 2 : "");
}

// the command Rex's Program Resume would start in this terminal again
static bool saved_resume_record(const char *sid, const char *bid, s32 pid, Buffer *run)
{
    Json *r = saved_block_sync(sid, bid, "program_resume_records", "{}");
    bool ok = false;
    const Json *recs = json_get(r, "records");
    for (const Json *rec = recs ? recs->child : NULL; rec && !ok; rec = rec->next)
    {
        const Json *owner = json_get(rec, "owner"), *cmd = json_get(rec, "command");
        if (!cmd || cmd->type != J_ARR || !cmd->child)
        {
            continue;
        }
        if ((s32)json_get_int(owner, "pid", -1, -1, INT32_MAX) != pid)
        {
            continue;
        }
        if (!json_get_bool(rec, "chosen", false) && !json_get_bool(rec, "trusted", false))
        {
            continue;
        }
        Buffer b = {0};
        bool good = true;
        for (const Json *a = cmd->child; a; a = a->next)
        {
            if (a->type != J_STR || !saved_typeable(a->s))
            {
                good = false;
            }
            else
            {
                if (b.len)
                {
                    buffer_append_byte(&b, ' ');
                }
                shell_quote(&b, a->s);
            }
        }
        if (good && b.len)
        {
            buffer_append_text(run, (char *)b.p);
            ok = true;
        }
        buffer_free(&b);
    }
    json_free(r);
    return ok;
}

// Claude Code: its conversation is the newest one in its directory that was
// written since it started (Claude keeps each in ~/.claude/projects/<dir>/<id>.jsonl)
static bool saved_is_claude(const Json *fg)
{
    const char *name = json_get_str(fg, "name", ""), *inv = json_get_str(fg, "invoked_path", "");
    const char *script = json_get_str(fg, "script", ""), *path = json_get_str(fg, "path", "");
    const char *ib = strrchr(inv, '/'), *sb = strrchr(script, '/');
    return !strcmp(name, "claude") || (ib && !strcmp(ib + 1, "claude")) || (sb && !strcmp(sb + 1, "claude")) ||
           strstr(path, "/claude/versions/");
}

static bool saved_claude_conversation(SaveContext *c, s32 pid, const char *cwd, char *id, u64 n)
{
    // (Claude's own CLAUDE_CONFIG_DIR, not rextty's: it may have been started with another)
    const char *home = getenv("HOME");
    char conf[1024] = "", dir[1200], mangled[1024];
    proc_environment_value(pid, "CLAUDE_CONFIG_DIR", conf, sizeof conf);
    u64 k = 0;
    for (const char *p = cwd; *p && k + 1 < sizeof mangled; p++)
    {
        mangled[k++] = isalnum((u8)*p) ? *p : '-';
    }
    mangled[k] = 0;
    if (!*conf && !home)
    {
        return false;
    }
    s32 size = *conf ? snprintf(dir, sizeof dir, "%s/projects/%s", conf, mangled)
                     : snprintf(dir, sizeof dir, "%s/.claude/projects/%s", home, mangled);
    if (size < 0 || size >= (s32)sizeof dir)
    { // (a cut path is another folder)
        return false;
    }
    f64 started = proc_started(pid);
    DIR *d = opendir(dir);
    if (!d)
    {
        return false;
    }
    struct dirent *e;
    f64 best = 0;
    while ((e = readdir(d)))
    {
        u64 l = strlen(e->d_name);
        if (l < 7 || strcmp(e->d_name + l - 6, ".jsonl") || l - 6 >= n)
        {
            continue;
        }
        char path[1500], cand[128];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        snprintf(cand, sizeof cand, "%.*s", (s32)(l - 6), e->d_name);
        bool plain = true; // (Claude names them by UUID; the id goes into a command line unquoted)
        for (const char *letter = cand; *letter; letter++)
        {
            plain &= isalnum((u8)*letter) || *letter == '-';
        }
        if (!plain)
        {
            continue;
        }
        struct stat st;
        if (stat(path, &st))
        {
            continue;
        }
        f64 m = (f64)st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9;
        if (m + 2 < started || m <= best)
        {
            continue; // (not this Claude's: older than it)
        }
        bool taken = false;
        for (s32 i = 0; i < c->used_count; i++)
        {
            taken |= !strcmp(c->used[i], cand);
        }
        if (taken)
        {
            continue;
        }
        best = m;
        snprintf(id, n, "%s", cand);
    }
    closedir(d);
    if (best == 0)
    {
        return false;
    }
    for (const char *p = id; *p; p++) // (it goes on a command line)
    {
        if (!isalnum((u8)*p) && *p != '-' && *p != '_')
        {
            return false;
        }
    }
    if (c->used_count < (s32)array_count(c->used))
    {
        copy_text(c->used[c->used_count++], sizeof c->used[0], id);
    }
    return true;
}

static bool proc_command(SaveContext *c, s32 pid, const char *shell_cwd, Buffer *run, char *program, u64 plen);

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

// Neovim's session brings a terminal buffer back by running its job again: for
// :terminal, the shell. What ran in that shell (htop, R) is typed into the new one
// by FILEx.vim, which Neovim runs after the session (matched by the buffer's name).
static void nvim_terminals(SaveContext *c, char *exe, char *sock, const char *file)
{
    char *expr = "luaeval(\"vim.json.encode(vim.tbl_map(function(b) return {name = vim.api.nvim_buf_get_name(b), "
                 "pid = vim.b[b].terminal_job_pid or 0} end, vim.tbl_filter(function(b) "
                 "return vim.bo[b].buftype == [[terminal]] end, vim.api.nvim_list_bufs())))\")";
    char *argv[] = {exe, "--server", sock, "--remote-expr", expr, NULL};
    static char out[65536];
    if (!proc_run_capture(argv, 1500, out, sizeof out))
    {
        return;
    }
    Json *list = json_parse(out, strlen(out));
    Buffer want = {0};
    s32 n = 0;
    for (const Json *t = list && list->type == J_ARR ? list->child : NULL; t; t = t->next)
    {
        s32 shell = (s32)json_get_int(t, "pid", 0, 0, INT32_MAX);
        s64 pgrp = proc_stat_field(shell, 5), fg = proc_stat_field(shell, 8);
        if (shell <= 0 || pgrp < 0 || fg <= 0 || fg == pgrp)
        {
            continue; // (only its shell: nothing to start)
        }
        char cwd[1024] = "", link[64], program[64] = "";
        snprintf(link, sizeof link, "/proc/%d/cwd", shell);
        s64 k = readlink(link, cwd, sizeof cwd - 1);
        cwd[k > 0 ? k : 0] = 0;
        Buffer run = {0};
        if (proc_command(c, (s32)fg, cwd, &run, program, sizeof program) && !strstr((char *)run.p, "]==]") &&
            !strstr(json_get_str(t, "name", ""), "]==]"))
        {
            buffer_append_text(&want, n++ ? "," : "[");
            buffer_append_text(&want, "{\"name\":");
            json_quote_str(&want, json_get_str(t, "name", ""));
            buffer_append_text(&want, ",\"run\":");
            json_quote_str(&want, (char *)run.p);
            buffer_append_byte(&want, '}');
            if (*program)
            {
                char typed[96];
                snprintf(typed, sizeof typed, "%s typed", program);
                saved_add_program(c, typed);
            }
        }
        buffer_free(&run);
    }
    json_free(list);
    if (n)
    {
        buffer_append_text(&want, "]");
        char x[1500];
        snprintf(x, sizeof x, "%.*sx.vim", (s32)(strlen(file) - 4), file);
        Buffer v = {0};
        buffer_append_text(&v, "\" Written by rextty: start again the programs that ran in these terminals\n"
                               "lua << EOF\n"
                               "local want = vim.json.decode([==[");
        buffer_append(&v, want.p, want.len);
        buffer_append_text(&v,
                           "]==])\n"
                           "local used = {}\n"
                           "local function send(b, run)\n"
                           "  local job = vim.b[b].terminal_job_id\n"
                           "  if job then vim.fn.chansend(job, run) end -- (typed: Enter is yours)\n"
                           "end\n"
                           "-- (the session gives each terminal buffer its old name back, old job's pid and all)\n"
                           "for _, b in ipairs(vim.api.nvim_list_bufs()) do\n"
                           "  local name = vim.api.nvim_buf_get_name(b)\n"
                           "  for i, w in ipairs(want) do\n"
                           "    if not used[i] and w.name == name then\n"
                           "      used[i] = true\n"
                           "      if vim.b[b].terminal_job_id then send(b, w.run)\n"
                           "      else vim.api.nvim_create_autocmd(\"TermOpen\", { buffer = b, once = true,\n"
                           "        callback = function() send(b, w.run) end }) end -- (hidden: it starts when shown)\n"
                           "      break\n"
                           "    end\n"
                           "  end\n"
                           "end\n"
                           "EOF\n");
        file_write(x, v.p, v.len);
        buffer_free(&v);
    }
    buffer_free(&want);
}

// Neovim writes its session (files, windows, tabs, cursor), asked by its own binary
static bool nvim_save_session(SaveContext *c, s32 pid, const char *file)
{
    char sock[600], exe[1024], out[256];
    s32 server;
    if (!nvim_socket(pid, sock, sizeof sock, &server))
    {
        return false;
    }
    char link[64];
    snprintf(link, sizeof link, "/proc/%d/exe", server);
    if (access(link, X_OK))
    {
        return false;
    }
    snprintf(exe, sizeof exe, "%s", link); // (its own binary, even if upgraded since: "/usr/bin/nvim (deleted)")
    if (strchr(file, '\''))
    {
        return false;
    }
    char expr[1900];
    // terminal buffers too, whatever 'sessionoptions' says; the file name escaped (| % # spaces);
    // the user's own v:this_session as it was (session plugins write to it)
    snprintf(expr, sizeof expr,
             "execute(['let g:rextty_ssop = &ssop', 'let g:rextty_ts = v:this_session', 'set ssop+=terminal', "
             "'exe ''mksession! '' . fnameescape(''%s'')', 'let &ssop = g:rextty_ssop', "
             "'let v:this_session = g:rextty_ts', 'unlet g:rextty_ssop g:rextty_ts'])",
             file);
    char *argv[] = {exe, "--server", sock, "--remote-expr", expr, NULL};
    if (!proc_run_capture(argv, 1500, out, sizeof out) || access(file, R_OK))
    {
        saved_add_warning(c, "%s didn't answer: its session wasn't saved (its command is typed instead)", "Neovim");
        return false;
    }
    nvim_terminals(c, exe, sock, file);
    char *argv2[] = {exe,
                     "--server",
                     sock,
                     "--remote-expr",
                     "len(filter(getbufinfo({'bufmodified':1}), 'getbufvar(v:val.bufnr, \"&buftype\") == \"\"'))",
                     NULL};
    if (proc_run_capture(argv2, 1500, out, sizeof out) && atoi(out) > 0)
    {
        saved_add_warning(c, "Neovim has unsaved changes (%s buffers): save them before killing the session", out);
    }
    return true;
}

// the process is the one Rex named: same executable (its own name for itself,
// python3, can differ from its file's, python3.13)
static bool proc_same(s32 pid, const char *name, const char *path)
{
    char link[64], exe[1024];
    snprintf(link, sizeof link, "/proc/%d/exe", pid);
    s64 k = readlink(link, exe, sizeof exe - 1);
    if (k > 0)
    {
        exe[k] = 0;
        u64 el = strlen(exe); // (upgraded while it runs)
        if (el > 10 && !strcmp(exe + el - 10, " (deleted)"))
        {
            exe[el - 10] = 0;
        }
        if (*path)
        {
            return !strcmp(exe, path);
        }
        const char *b = strrchr(exe, '/');
        if (!strcmp(b ? b + 1 : exe, name))
        {
            return true;
        }
    }
    return proc_is(pid, name);
}

// the program's command line, as typed (only for the process Rex named)
// A program run from a directory that isn't on PATH, under a name that is: by that
// name. R's /usr/bin/R script runs /usr/lib/R/bin/exec/R, which needs what the
// script sets up, so "R", not the path, starts it again.
static const char *proc_on_path(const char *argv0)
{
    const char *base = strrchr(argv0, '/'), *path = getenv("PATH");
    if (argv0[0] != '/' || !base || !base[1] || !path)
    {
        return argv0;
    }
    u64 dlen = (u64)(base - argv0);
    bool dir_on_path = false, found = false;
    for (const char *p = path; *p;)
    {
        u64 l = strcspn(p, ":");
        if (l == dlen && !strncmp(p, argv0, l))
        {
            dir_on_path = true;
        }
        char cand[1200];
        snprintf(cand, sizeof cand, "%.*s/%s", (s32)l, p, base + 1);
        if (l && access(cand, X_OK) == 0)
        {
            found = true;
        }
        p += l + (p[l] == ':');
    }
    return !dir_on_path && found ? base + 1 : argv0;
}

static bool proc_cmdline(s32 pid, const char *name, const char *path, Buffer *run)
{
    char raw[8192];
    u64 len;
    if (!proc_same(pid, name, path) || !proc_read(pid, "cmdline", raw, sizeof raw, &len) || !len)
    {
        return false;
    }
    if (len == sizeof raw - 1)
    {
        return false; // (cut short)
    }
    Buffer b = {0};
    for (u64 i = 0; i < len;)
    {
        const char *arg = raw + i;
        if (!saved_typeable(arg))
        {
            buffer_free(&b);
            return false;
        }
        if (b.len)
        {
            buffer_append_byte(&b, ' ');
        }
        shell_quote(&b, i == 0 ? proc_on_path(arg) : arg);
        i += strlen(arg) + 1;
    }
    buffer_append_text(run, b.p ? (char *)b.p : "");
    bool ok = b.len > 0;
    buffer_free(&b);
    return ok;
}

// How to start a process again, from /proc alone (a program in one of Neovim's
// terminals: Rex doesn't know it): Claude Code on its conversation, else its command line
static bool proc_command(SaveContext *c, s32 pid, const char *shell_cwd, Buffer *run, char *program, u64 plen)
{
    char comm[64] = "", exe[1024] = "", cwd[1024] = "", link[64], id[128];
    proc_read(pid, "comm", comm, sizeof comm, NULL);
    comm[strcspn(comm, "\n")] = 0;
    snprintf(link, sizeof link, "/proc/%d/exe", pid);
    s64 k = readlink(link, exe, sizeof exe - 1);
    exe[k > 0 ? k : 0] = 0;
    snprintf(link, sizeof link, "/proc/%d/cwd", pid);
    k = readlink(link, cwd, sizeof cwd - 1);
    cwd[k > 0 ? k : 0] = 0;
    const char *base = strrchr(exe, '/');
    base = base ? base + 1 : exe;
    if (!strcmp(comm, "claude") || strstr(exe, "/claude/versions/"))
    {
        snprintf(program, plen, "claude");
        if (saved_claude_conversation(c, pid, cwd, id, sizeof id))
        {
            buffer_printf(run, "claude --resume %s", id);
        }
        else
        {
            buffer_append_text(run, "claude");
        }
    }
    else
    {
        snprintf(program, plen, "%.63s", *base ? base : comm);
        if (!proc_cmdline(pid, *base ? base : comm, exe, run))
        {
            return false;
        }
    }
    if (*cwd && *shell_cwd && strcmp(cwd, shell_cwd) != 0)
    { // (it ran somewhere else than its shell is)
        Buffer w = {0};
        buffer_append_text(&w, "cd ");
        shell_quote(&w, cwd);
        buffer_append_text(&w, " && ");
        buffer_append(&w, run->p, run->len);
        buffer_free(run);
        *run = w;
    }
    return true;
}
