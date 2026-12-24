// What the rest of rextty uses from nvim.c (the file says what it does).
#ifndef REXTTY_SESSION_NVIM_H
#define REXTTY_SESSION_NVIM_H

// Neovim from outside, and /proc (nvim.c)
static bool proc_read(s32 pid, const char *what, char *out, u64 n, u64 *len);
static bool proc_is(s32 pid, const char *name);
static bool nvim_socket(s32 pid, char *sock, u64 n, s32 *server);
static bool nvim_waits(s32 pid, s32 timeout_ms);
static bool nvim_focused_busy(void);
// the focused pane's Neovim puts its cursor on that cell of its screen, whatever its 'mouse'; false: it can't be asked
static bool nvim_place_cursor(s32 x, s32 y);

#endif
