// What the rest of rextty uses from commands.c (the file says what it does).
#ifndef REXTTY_COMMANDS_COMMANDS_H
#define REXTTY_COMMANDS_COMMANDS_H

// a parsed command line
#define MAX_ARGS 32
typedef struct
{
    s32 argc;
    char *argv[MAX_ARGS];
    bool bang;        // the name ended with '!'
    const char *rest; // the text after the name (for commands that take a line)
} Args;
typedef s32 (*CmdFn)(Args *a);

static const char *command_arg(Args *a, s32 i);
static const char *command_text_after(Args *a, s32 words);
static s32 command_detach(Args *a);
static s32 command_sessionclose(Args *a);
static s32 command_serverstop(Args *a);
static s32 command_sessionnew(Args *a);
static s32 command_session(Args *a);
static s32 command_sessions(Args *a);
static s32 command_sessionnext(Args *a);
static s32 command_sessionprevious(Args *a);
static s32 command_sessionrename(Args *a);
static s32 command_tabnew(Args *a);
static s32 command_tabnext(Args *a);
static s32 command_tabprevious(Args *a);
static s32 command_tabrename(Args *a);
static s32 command_tabclose(Args *a);
static s32 command_tabonly(Args *a);
static s32 command_panesplit(Args *a);
static s32 command_panefocus(Args *a);
static s32 command_panenavigate(Args *a);
// the direction the first argument names: 0 left, 1 down, 2 up, 3 right; -1 (and fail) if none
static s32 command_direction_arg(Args *a);
static s32 command_paneresize(Args *a);
static s32 command_panezoom(Args *a);
static s32 command_paneclose(Args *a);
static s32 command_paneonly(Args *a);
// TEXT: typed into the pane; nothing: the next key is sent to it as it is
static s32 command_panesend(Args *a);
static s32 command_fontincrease(Args *a);
static s32 command_fontdecrease(Args *a);
static s32 command_fontreset(Args *a);
static s32 command_redraw(Args *a);
static s32 command_reload(Args *a);

#endif
