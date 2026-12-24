// What Lua starts that ends later: timers (rextty.timer) and programs (rextty.system, as Neovim's vim.system). Their
// functions run from app_tick, never in the middle of other work, and a program's output is read as it comes (the
// front ends poll its pipes as they poll the panes' streams), so nothing waits for it.

enum
{
    ASYNC_OUTPUT_MAX = 16 << 20, // a program's stdout or stderr kept, at most (what follows is read and dropped)
    ASYNC_STDIN_MAX = 65536,     // what a pipe takes without waiting for the program to read it
    ASYNC_REAP_MS = 10,          // its pipes closed, the program not reaped yet: look again this soon...
    ASYNC_REAP_SLOW_MS = 500,    // ...and this often once it has gone on running for a second (it closed them early)
    ASYNC_PROCESS_MAX = 32,      // programs at once (the front ends watch two pipes of each: 64)
    ASYNC_END_MS = 100,          // how long the killed ones are waited for, when they all go
    ASYNC_DUE_MAX = 64,          // timers run in one tick (a flood waits for the next)
};

typedef struct
{
    AsyncTimer *timers; // (in config_arena: they belong to the Lua state, and go with it)
    s32 timer_count, timer_capacity;
    AsyncProcess *processes;
    s32 process_count, process_capacity;
    s32 last_id; // (the timers' and the programs' ids are never given twice)
} AsyncState;
static AsyncState async_state;

static s32 async_timer_set(f64 ms, f64 every_ms, s32 ref)
{
    AsyncTimer *timer =
        arena_array_push(config_arena, async_state.timers, async_state.timer_count, async_state.timer_capacity);
    *timer = (AsyncTimer){.id = ++async_state.last_id, .ref = ref, .at = time_now_ms() + ms, .every_ms = every_ms};
    return timer->id;
}

static void async_timer_del(s32 id)
{
    for (s32 i = 0; i < async_state.timer_count; i++)
    {
        if (async_state.timers[i].id == id)
        {
            config_unref(async_state.timers[i].ref);
            async_state.timers[i] = async_state.timers[--async_state.timer_count];
            return;
        }
    }
}

static const AsyncTimer *async_timers(s32 *count)
{
    *count = async_state.timer_count;
    return async_state.timers;
}

static void async_close_pipe(s32 *fd)
{
    if (*fd >= 0)
    {
        close(*fd);
        *fd = -1;
    }
}

static s32 async_system(const char *const *argv, const char *cwd, const char *stdin_text, u64 stdin_size,
                        f64 timeout_ms, s32 ref)
{
    if (stdin_size > ASYNC_STDIN_MAX)
    {
        fail("stdin is at most %d bytes", ASYNC_STDIN_MAX);
        return -1;
    }
    if (async_state.process_count >= ASYNC_PROCESS_MAX)
    {
        fail("at most %d programs at once", ASYNC_PROCESS_MAX);
        return -1;
    }
    s32 out[2] = {-1, -1}, err[2] = {-1, -1}, in[2] = {-1, -1};
    if (pipe2(out, O_CLOEXEC) || pipe2(err, O_CLOEXEC) || (stdin_text && pipe2(in, O_CLOEXEC)))
    {
        fail("can't make a pipe: %s", strerror(errno));
        s32 *all[] = {&out[0], &out[1], &err[0], &err[1], &in[0], &in[1]};
        for (u64 i = 0; i < array_count(all); i++)
        {
            async_close_pipe(all[i]);
        }
        return -1;
    }
    // rextty's own signal handlers must not run in the child: one tells rextty itself to leave (:kill() at once)
    sigset_t all_signals, signals;
    sigfillset(&all_signals);
    pthread_sigmask(SIG_SETMASK, &all_signals, &signals);
    pid_t pid = fork();
    if (pid == 0)
    {             // (only what is safe after fork in a program with threads: GTK's)
        setsid(); // (its own session: it can't take the terminal rextty runs in; its group is its pid, for kill)
        for (s32 i = 1; i < 32; i++)
        { // (SIGPIPE too: rextty ignores it, and an ignored signal stays ignored across exec)
            signal(i, SIG_DFL);
        }
        pthread_sigmask(SIG_SETMASK, &signals, NULL);
        s32 null = open("/dev/null", O_RDONLY | O_CLOEXEC);
        dup2(stdin_text ? in[0] : null, 0);
        dup2(out[1], 1);
        dup2(err[1], 2);
        if (cwd && chdir(cwd))
        {
            static const char message[] = "rextty.system: can't go to the directory\n";
            s64 ignored = write(2, message, sizeof message - 1);
            (void)ignored;
            _exit(127);
        }
        execvp(argv[0], (char *const *)argv);
        static const char message[] = "rextty.system: can't run the program\n";
        s64 ignored = write(2, message, sizeof message - 1);
        (void)ignored;
        _exit(127);
    }
    pthread_sigmask(SIG_SETMASK, &signals, NULL);
    async_close_pipe(&out[1]);
    async_close_pipe(&err[1]);
    async_close_pipe(&in[0]);
    if (pid < 0)
    {
        fail("can't start %s: %s", argv[0], strerror(errno));
        async_close_pipe(&out[0]), async_close_pipe(&err[0]), async_close_pipe(&in[1]);
        return -1;
    }
    if (stdin_text)
    { // (a pipe holds 64 KiB: this doesn't wait; a program that quit at once makes it fail, and that's no matter)
        signal(SIGPIPE, SIG_IGN); // (a program that quit before reading: write fails, rextty goes on)
        s64 ignored = write(in[1], stdin_text, stdin_size);
        (void)ignored;
        async_close_pipe(&in[1]);
    }
    fcntl(out[0], F_SETFL, fcntl(out[0], F_GETFL) | O_NONBLOCK);
    fcntl(err[0], F_SETFL, fcntl(err[0], F_GETFL) | O_NONBLOCK);
    AsyncProcess *process =
        arena_array_push(config_arena, async_state.processes, async_state.process_count, async_state.process_capacity);
    *process = (AsyncProcess){.id = ++async_state.last_id, .pid = pid, .out_fd = out[0], .err_fd = err[0], .ref = ref};
    process->kill_at = timeout_ms > 0 ? time_now_ms() + timeout_ms : 0;
    return process->id;
}

// a signal to the program and what it started (its process group, made by setsid); to the program alone when the
// group isn't there yet (setsid not run yet in the child)
static s32 async_signal(pid_t pid, s32 signal_number)
{
    return kill(-pid, signal_number) == 0 ? 0 : kill(pid, signal_number);
}

static bool async_kill(s32 id, s32 signal_number)
{
    for (s32 i = 0; i < async_state.process_count; i++)
    {
        AsyncProcess *process = &async_state.processes[i];
        if (process->id == id && process->pid > 0)
        {
            return async_signal(process->pid, signal_number) == 0;
        }
    }
    return false;
}

static s32 async_fds(s32 *out, s32 max)
{
    s32 count = 0;
    for (s32 i = 0; i < async_state.process_count; i++)
    {
        const AsyncProcess *process = &async_state.processes[i];
        if (process->out_fd >= 0 && count < max)
        {
            out[count++] = process->out_fd;
        }
        if (process->err_fd >= 0 && count < max)
        {
            out[count++] = process->err_fd;
        }
    }
    return count;
}

static void async_readable(s32 fd)
{
    for (s32 i = 0; i < async_state.process_count; i++)
    {
        AsyncProcess *process = &async_state.processes[i];
        bool is_out = process->out_fd == fd;
        if (!is_out && process->err_fd != fd)
        {
            continue;
        }
        Buffer *kept = is_out ? &process->out : &process->err;
        u8 chunk[65536]; // (one read a turn: a program that writes without end can't hold up frames and keys)
        s64 n = read(fd, chunk, sizeof chunk);
        if (n > 0)
        {
            if (kept->len < ASYNC_OUTPUT_MAX)
            {
                buffer_append(kept, chunk, MIN((u64)n, ASYNC_OUTPUT_MAX - kept->len));
            }
            return;
        }
        if (n == 0 || (errno != EAGAIN && errno != EINTR))
        { // (the end: the program closed it, or ended)
            async_close_pipe(is_out ? &process->out_fd : &process->err_fd);
            if (process->out_fd < 0 && process->err_fd < 0)
            {
                process->closed_at = time_now_ms();
            }
        }
        return;
    }
}

// on_exit({ code, signal, stdout, stderr }) for a program that ended, as vim.system's
static void async_call_on_exit(const AsyncProcess *process, s32 status)
{
    if (!config_lua || process->ref <= 0)
    {
        return;
    }
    clear_error(); // (a call from Lua's side starts clean)
    lua_rawgeti(config_lua, LUA_REGISTRYINDEX, process->ref);
    lua_createtable(config_lua, 0, 4);
    lua_pushinteger(config_lua, WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
    lua_setfield(config_lua, -2, "code");
    lua_pushinteger(config_lua, WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    lua_setfield(config_lua, -2, "signal");
    lua_pushlstring(config_lua, process->out.len ? (const char *)process->out.p : "", process->out.len);
    lua_setfield(config_lua, -2, "stdout");
    lua_pushlstring(config_lua, process->err.len ? (const char *)process->err.p : "", process->err.len);
    lua_setfield(config_lua, -2, "stderr");
    config_pcall(1, 0);
    clear_error(); // (notified)
}

static f64 async_tick(f64 now)
{
    s32 due[ASYNC_DUE_MAX], due_count = 0;
    f64 due_at[ASYNC_DUE_MAX];
    for (s32 i = 0; i < async_state.timer_count && due_count < ASYNC_DUE_MAX; i++)
    {
        if (now < async_state.timers[i].at)
        {
            continue;
        }
        s32 k = due_count++; // (in the order they were due, as Neovim's run: a few, sorted as they come)
        for (; k > 0 && due_at[k - 1] > async_state.timers[i].at; k--)
        {
            due[k] = due[k - 1], due_at[k] = due_at[k - 1];
        }
        due[k] = async_state.timers[i].id, due_at[k] = async_state.timers[i].at;
    }
    for (s32 k = 0; k < due_count; k++)
    { // (each looked up again: the one before may have deleted it)
        for (s32 i = 0; i < async_state.timer_count; i++)
        {
            AsyncTimer *timer = &async_state.timers[i];
            if (timer->id != due[k])
            {
                continue;
            }
            s32 ref = timer->ref;
            bool once = timer->every_ms <= 0;
            if (once)
            {
                async_state.timers[i] = async_state.timers[--async_state.timer_count]; // (its ref: after the call)
            }
            else
            {
                timer->at = now + timer->every_ms;
            }
            clear_error(); // (a call from Lua's side starts clean)
            config_call_ref(ref);
            clear_error(); // (notified)
            if (once)
            {
                config_unref(ref); // (a timer that repeats keeps it till rextty.timer.del)
            }
            break;
        }
    }
    f64 wake = 0;
    for (s32 i = 0; i < async_state.process_count;)
    {
        AsyncProcess *process = &async_state.processes[i];
        if (process->kill_at && now >= process->kill_at && !process->killed)
        {
            process->killed = true;
            async_signal(process->pid, SIGTERM);
        }
        s32 status = 0;
        if (process->out_fd < 0 && process->err_fd < 0 && waitpid(process->pid, &status, WNOHANG) == process->pid)
        {
            AsyncProcess done = *process; // (on_exit may start another, which can move the array)
            async_state.processes[i] = async_state.processes[--async_state.process_count];
            async_call_on_exit(&done, status);
            config_unref(done.ref);
            buffer_free(&done.out), buffer_free(&done.err);
            continue;
        }
        bool closed = process->out_fd < 0 && process->err_fd < 0;
        f64 reap_ms = now - process->closed_at < 1000 ? ASYNC_REAP_MS : ASYNC_REAP_SLOW_MS;
        f64 at = closed ? now + reap_ms : process->killed ? 0 : process->kill_at;
        if (at)
        {
            wake = wake ? MIN(wake, at) : at;
        }
        i++;
    }
    for (s32 i = 0; i < async_state.timer_count; i++)
    {
        wake = wake ? MIN(wake, async_state.timers[i].at) : async_state.timers[i].at;
    }
    return wake;
}

static void async_clear(void)
{
    for (s32 i = 0; i < async_state.timer_count; i++)
    {
        config_unref(async_state.timers[i].ref);
    }
    async_state.timer_count = 0;
    f64 until = time_now_ms() + ASYNC_END_MS;
    for (s32 i = 0; i < async_state.process_count; i++)
    {
        async_signal(async_state.processes[i].pid, SIGKILL);
    }
    for (s32 i = 0; i < async_state.process_count; i++)
    {
        AsyncProcess *process = &async_state.processes[i];
        while (waitpid(process->pid, NULL, WNOHANG) == 0 && time_now_ms() < until)
        { // (at once, but for one of root's, sudo: it can't be killed, and isn't waited for)
            usleep(1000);
        }
        async_close_pipe(&process->out_fd), async_close_pipe(&process->err_fd);
        config_unref(process->ref);
        buffer_free(&process->out), buffer_free(&process->err);
    }
    async_state = (AsyncState){.last_id = async_state.last_id}; // (the arrays go with config_arena)
}
