// Small helpers: checked allocation (for arena blocks and buffers), a growable byte string, logging, time.
#ifndef REXTTY_UTIL_H
#define REXTTY_UTIL_H

#undef MIN
#undef MAX
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

// Called before exiting on a fatal error (set by the host terminal code).
static _Noreturn void die(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define LOG(...) log_message(__VA_ARGS__)

// A growable byte string, always NUL-terminated past len. It grows in its arena when it has one; without one it is
// the program's one heap object that grows alone (its owner frees it), for text built up a piece at a time.
typedef struct
{
    u8 *p;
    u64 len, cap;
    Arena *arena;
} Buffer;

// The heap, for arena blocks and Buffers only (everything else is in an arena). Failures end the program, after
// restoring the terminal.
static void *xmalloc(u64 n);
static void buffer_reserve(Buffer *b, u64 extra);
static void buffer_append(Buffer *b, const void *data, u64 n);
static void buffer_append_text(Buffer *b, const char *s);
static void buffer_append_byte(Buffer *b, char c);
static inline void buffer_append_base64(Buffer *b, const void *data, u64 size);
static void buffer_printf(Buffer *b, const char *fmt, ...);
// drop the first n bytes
static void buffer_consume(Buffer *b, u64 n);
static void buffer_clear(Buffer *b);
static void buffer_free(Buffer *b);
// monotonic
static f64 time_now_ms(void);
// wait for poll's events on fd until the deadline, whatever signals come. False: the time is over, or fd can't be
// polled
static bool fd_wait(s32 fd, s32 events, f64 deadline);
static bool random_fill(void *p, u64 n);
static bool text_list_has(const char *list, const char *word);
static void copy_text(char *dst, u64 n, const char *src);
// the length of text cut to at most max bytes, not in the middle of a character ("%.*s")
static s32 text_cut(const char *text, s32 max);
static void text_append(char *out, u64 size, u64 *used, const char *separator, const char *word);
static s32 utf8_encode(u32 cp, char *out);
static s32 utf8_len(u8 c);
static s32 utf8_decode(const u8 *p, u64 n, s32 *len);
// the UTF-8 character at c is a control character (C0, DEL, C1) or not UTF-8
static bool text_is_control(const char *c);
static void text_drop_controls(char *text);
static bool data_dir(const char *what, char *out, u64 n);
static void file_make_dirs(const char *path, mode_t mode);
static bool file_write(const char *path, const void *data, u64 len);
static s32 file_lock(const char *path);
// a URL's host is this machine: none, localhost or its name
static bool host_is_here(const char *host, u64 length);
static char *file_read(Arena *arena, const char *path, u64 *len);
// a file of rextty's in its data folder, written when missing or different: its path in out
static bool data_file_write(const char *name, const char *contents, u64 size, char *out, u64 n);
static _Noreturn void process_exec_quiet(const char *const *argv);
// a program run on its own (no waiting, no output); argv ends with NULL
static bool process_spawn_detached(const char *const *argv);

#endif
