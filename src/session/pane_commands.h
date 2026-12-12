// What the rest of rextty uses from pane_commands.c (the file says what it does).
#ifndef REXTTY_SESSION_PANE_COMMANDS_H
#define REXTTY_SESSION_PANE_COMMANDS_H

static s32 command_paneswap(Args *a);
static void choice_free(void);
static void choice_begin(void);
static void choice_add(const char *id, const char *line);
static s32 choice_open(const char *prompt, SelectDone done);
static s32 command_panetotab(Args *a);
static s32 command_tabmove(Args *a);
static s32 command_tabtosession(Args *a);
static s32 command_panefloat(Args *a);
static s32 command_floatnew(Args *a);
// the focused float minimized, or the minimized ones back; "all": every float minimized
static s32 command_floatminimize(Args *a);
// the tab's floats, to bring one back (enter) or minimize it (ctrl-x)
static s32 command_floats(Args *a);
// every pane of every session, to go to one
static s32 command_panes(Args *a);
static s32 command_pane(Args *a);
// name the focused pane
static s32 command_panerename(Args *a);
// the ports the tab's programs listen on, to open one in the browser
static s32 command_ports(Args *a);
static s32 command_panebalance(Args *a);
static s32 command_panescroll(Args *a);

#endif
