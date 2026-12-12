// What the rest of rextty uses from cli.c (the file says what it does).
#ifndef REXTTY_APPS_CLI_H
#define REXTTY_APPS_CLI_H

static void cli_usage(FILE *f);
static s32 cli_sessions(void);
static s32 cli_sessionclose(const char *name);
static s32 cli_serverstop(bool yes);
static s32 cli_events(s32 seconds);
static s32 cli_help(const char *topic);

#endif
