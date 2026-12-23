// What the rest of rextty uses from pane_commands.c (the file says what it does).
#ifndef REXTTY_SESSION_PANE_COMMANDS_H
#define REXTTY_SESSION_PANE_COMMANDS_H

// the tiled pane that the focus goes to from p that way (0 left, 1 down, 2 up, 3 right), as Rex's focus_direction
// chooses: of several beside it, the one focused last. NULL: none, or only Rex knows.
static Pane *pane_to_focus(Pane *pane, s32 dir);
// the window of the tab focused before the current one (Neovim's <C-w>p), NULL: none
static Pane *pane_focused_before(void);
static s32 command_windowswap(Args *a);
static s32 command_windowmove(Args *a);
static void choice_free(void);
static void choice_begin(void);
static void choice_add(const char *id, const char *line);
// its rows are cells (picker_align): in columns with these titles
static void choice_align(const char *titles);
// done: called with the choice (choice.ids[index]) when there is one; refresh: the command that makes the list
// (PickerOptions.refresh), or NULL; empty: said when there is nothing to choose (NULL: an error)
typedef void (*ChoiceDone)(s32 index);
static s32 choice_open(const char *prompt, ChoiceDone done, const char *refresh, const char *empty);
// a pane, hidden or in a tab, into a new tab before before_tab ("": last); then: called once it is there
typedef void (*PaneInNewTab)(const char *window_id, const char *block_id);
static void pane_to_new_tab(const char *block_id, const char *before_tab, PaneInNewTab then);
static s32 command_windowtotab(Args *a);
static s32 command_tabmove(Args *a);
static s32 command_tabs(Args *a);
static s32 command_tabtosession(Args *a);
static s32 command_buffertosession(Args *a);
// a float's place and size, as fractions of the tab's: x, y, w, h (saved ones have the same)
static void float_bounds(const Json *layer, f64 bounds[4]);
static s32 command_windowfloat(Args *a);
static s32 command_floatnew(Args *a);
static s32 command_floatmove(Args *a);
static s32 command_floatresize(Args *a);
static s32 command_floatraise(Args *a);
static s32 command_floatlower(Args *a);
static s32 command_floatclose(Args *a);
// the focused float minimized, or the minimized ones back; "all": every float minimized
static s32 command_floatminimize(Args *a);
// the tab's floats, to bring one back (enter) or minimize it (ctrl-x)
static s32 command_floats(Args *a);
// the session's buffers, to show one here; every session's, to go to one
static s32 command_buffers(Args *a);
static s32 command_allbuffers(Args *a);
static s32 command_buffer(Args *a);
// name the focused pane
static s32 command_bufferrename(Args *a);
// the ports the tab's programs listen on, to open one in the browser
static s32 command_ports(Args *a);
// Rex's clear and reset of the focused pane's terminal (or of the pane a target names)
static s32 command_bufferclear(Args *a);
static s32 command_bufferreset(Args *a);
static s32 command_windowbalance(Args *a);
static s32 command_windowscroll(Args *a);

#endif
