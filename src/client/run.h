// Attached to a session: the event loop, layout, input and drawing.
#ifndef REXTTY_CLIENT_RUN_H
#define REXTTY_CLIENT_RUN_H

// "rextty sessionrestore NAME": the saved session to bring back and attach to at the start
static const char *app_restore;
// "rextty -S SERVER": the server to attach to (a label of Rex's host list or an address), NULL for this machine's
static const char *app_server;
// "rextty --clean": no init.lua (nor the themes in its folder): the defaults
static bool app_clean;

// app.c: what the frontends call
// connect, read init.lua, attach
static s32 app_start(const char *name);
static void app_rex_readable(void);
static void app_pane_readable(Pane *pane);
static Pane *app_pane_by_gen(u64 gen);
// ms until it's due again
static s32 app_tick(void);
static inline bool app_needs_compose(void);

#endif
