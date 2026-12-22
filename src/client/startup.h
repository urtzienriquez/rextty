// What the rest of rextty uses from startup.c (the file says what it does).
#ifndef REXTTY_CLIENT_STARTUP_H
#define REXTTY_CLIENT_STARTUP_H

static s32 app_attach(const char *name, s32 depth);
static void app_start_reconnecting(void);
static void app_try_reconnect(void);
// the probe of a reconnection given up (another server, the end)
static void app_end_probe(void);
static void app_finish(void);
// A window opens at its own size, and the window manager gives it another right after (qtile under Wayland: 75 ms).
// Told both, a full-screen program already running may not draw its screen whole again (opencode). So when rextty
// starts, programs are told their size once the window's has rested this long.
enum
{
    WINDOW_SETTLE_MS = 250
};
static void app_resize(s32 cols, s32 rows, s32 cell_w, s32 cell_h);
// a program set its title (OSC 0/2)
static void app_on_title(void);
// a pane's terminal reflows to a new size: before, then after
static void app_on_pane_resize(Pane *p, bool before);
// a pane's history was restored: that many rows more, above the ones it had
static void app_on_pane_history(Pane *p, s32 rows);
// a pane's terminal is going: nothing may keep pointers into it
static void app_on_pane_unmirror(Pane *p);

#endif
