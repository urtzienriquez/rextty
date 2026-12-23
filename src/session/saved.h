// What the rest of rextty uses from saved.c (the file says what it does).
#ifndef REXTTY_SESSION_SAVED_H
#define REXTTY_SESSION_SAVED_H

static bool saved_name_is_good(const char *name);
static void file_remove_dir(const char *dir);
static s32 saved_time_left(s32 want);
static Json *saved_block_sync(const char *sid, const char *bid, const char *method, const char *args);
static bool proc_run_capture(char *const argv[], s32 timeout_ms, char *out, u64 n);
// a variable of a process's environment, into out
static bool proc_environment_value(s32 pid, const char *name, char *out, u64 n);
// a process's field from /proc/PID/stat, by number (4 parent, 22 start); -1: no such process
static s64 proc_stat_field(s32 pid, s32 field);
static f64 proc_started(s32 pid);
static void shell_quote(Buffer *b, const char *s);
static bool saved_typeable(const char *s);

#endif
