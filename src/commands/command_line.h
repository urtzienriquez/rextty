// What the rest of rextty uses from command_line.c (the file says what it does).
#ifndef REXTTY_COMMANDS_COMMAND_LINE_H
#define REXTTY_COMMANDS_COMMAND_LINE_H

static void command_line(const char *initial);
// the whole name of a command from what is typed of it ("res"); -1 (and fail) when several begin so
static s32 command_resolve(const char *typed, char *name, u64 size);
// commands.c
// 0 or -1 with err
static s32 command_run(const char *line);

#endif
