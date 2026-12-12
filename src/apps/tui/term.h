// The host terminal (Ghostty): raw mode, the alternate screen, its size, and
// the input modes we mirror from the focused pane.
#ifndef REXTTY_TUI_TERM_H
#define REXTTY_TUI_TERM_H

// input modes that change how the host encodes keys: mirrored from the
// focused pane so its bytes can pass straight through
typedef struct
{
    bool cursor_keys;     // DECCKM (1)
    bool keypad;          // DECKPAM (66)
    bool bracketed_paste; // 2004
    bool focus_events;    // 1004
    u8 kitty_flags;       // CSI = flags u
    bool mouse;           // report buttons and drags (1002 + SGR 1006)
} HostModes;

static s32 term_write(const void *data, u64 n);
// -1 if stdin/stdout isn't a terminal
static s32 term_setup(void);
static void term_restore(void);
static void term_size(s32 *cols, s32 *rows, s32 *cell_w, s32 *cell_h);
// readable on SIGWINCH / SIGTERM / SIGHUP / SIGCHLD
static s32 term_signal_fd(void);
// drain the signal fd: sets *resized / *quit / *child
static void term_read_signals(bool *resized, bool *quit, bool *child, bool *cont);
// emit only what changed
static void term_set_modes(Buffer *out, const HostModes *m);
static void term_continue(void);
// a theme's colours in the host terminal while rextty is in it (put back when it leaves, or stops); NULL: the
// host's own again
static void term_set_colors(const Theme *theme);

#endif
