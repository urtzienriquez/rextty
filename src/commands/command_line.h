// What the rest of rextty uses from command_line.c (the file says what it does).
#ifndef REXTTY_COMMANDS_COMMAND_LINE_H
#define REXTTY_COMMANDS_COMMAND_LINE_H

static void command_line(const char *initial);
// commands.c
// 0 or -1 with err
static s32 command_run(const char *line);

#endif
