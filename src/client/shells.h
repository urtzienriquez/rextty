// What the rest of rextty uses from shells.c (the file says what it does).
#ifndef REXTTY_CLIENT_SHELLS_H
#define REXTTY_CLIENT_SHELLS_H

// rextty's bash integration as a file of its own, for a bash it doesn't start (written at start)
static void shell_bash_integration_file(void);
// a shell block's command when it starts something first: its argv as JSON strings, each after a comma
static void shell_launch(Buffer *b, char *argv0, u64 n);
// the options of a shell block that Rex keeps for when it brings a session back: the shell, without its command (comma:
// after one; true if anything was written)
static bool shell_kept_options(Buffer *b, bool comma);
// a new shell's options (after a comma)
static void shell_options(Buffer *b, bool comma);
// program: a command line to run in place of the shell (NULL: the shell)
static void shell_block(Buffer *b, const char *cwd, const char *program);
// a new tab, split or float (method) with a shell (or program), in the focused pane's directory; a new tab goes
// before the tab before_tab (NULL: last)
// in_place_of (NULL: none): the window it was made beside, which leaves its place to it
static void shell_new(const char *method, const char *extra, const char *program, const char *before_tab,
                      const char *in_place_of);
// session.new_window with these members, before a tab (NULL: last)
static void shell_new_tab(const char *members, const char *before_tab);
// how much of the end of a buffer's id the mark of a program's end has: enough to tell buffers apart, and short enough
// for the mark to be read whole (Pane.mark_tail)
#define SHELL_PLACE_ID 8
// a program that took a window's place ended (OSC 7701;Q=ID;CODE in its pane; mark: from ID on): noted, and done from
// app_tick
static void shell_on_place_back(const Pane *pane, const u8 *mark, u64 size);
static void shell_give_place_back(void);

#endif
