// What the rest of rextty uses from normal_run.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_RUN_H
#define REXTTY_MODES_NORMAL_RUN_H

static void normal_enter(bool by_wheel);
static void normal_exit(void);
static void normal_pane_gone(Pane *p);
static void normal_free(void);
static void normal_run(s32 cmd, s32 count, u32 ch);
// a NORMAL command by its name (search-next, next-prompt), as a key bound to it runs it, in NORMAL mode
static void normal_run_named(const char *name);

#endif
