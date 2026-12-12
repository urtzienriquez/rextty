// What the rest of rextty uses from async.c (the file says what it does).
#ifndef REXTTY_COMMANDS_ASYNC_H
#define REXTTY_COMMANDS_ASYNC_H

// a timer of rextty.timer.set: its function runs at `at`, and again every every_ms (0: once)
typedef struct
{
    s32 id;
    s32 ref; // the Lua function
    f64 at;  // (the monotonic clock's ms)
    f64 every_ms;
} AsyncTimer;

// a program of rextty.system, running: its output read as it comes, on_exit called once it ended
typedef struct
{
    s32 id;
    pid_t pid;
    s32 out_fd, err_fd; // -1 once closed
    Buffer out, err;    // (on the heap: freed when it is done)
    s32 ref;            // on_exit (0: none)
    f64 kill_at;        // its timeout_ms ends (0: none)
    bool killed;        // (by kill() or its timeout: the signal is in the result)
    f64 closed_at;      // both pipes closed (0: not yet): it is looked for less often as it goes on running
} AsyncProcess;

// a timer: its id
static s32 async_timer_set(f64 ms, f64 every_ms, s32 ref);
// false if there is no such timer
static bool async_timer_del(s32 id);
// the timers, as they are
static const AsyncTimer *async_timers(s32 *count);
// a program, run without a shell, its input (stdin_size bytes, at most a pipe's 64 KiB) written at once: its id, or
// -1 with an error
static s32 async_system(const char *const *argv, const char *cwd, const char *stdin_text, u64 stdin_size,
                        f64 timeout_ms, s32 ref);
// a signal to a program still running; false if it isn't
static bool async_kill(s32 id, s32 signal);
// the pipes to watch (a front end polls them, as it does the panes' streams): their count
static s32 async_fds(s32 *out, s32 max);
static void async_readable(s32 fd);
// the timers due run, the programs that ended call on_exit: when it wants to run again (0: no need)
static f64 async_tick(f64 now);
// every timer and program goes, before config_arena (init.lua runs again, or rextty ends)
static void async_clear(void);

#endif
