// What the rest of rextty uses from shells.c (the file says what it does).
#ifndef REXTTY_CLIENT_SHELLS_H
#define REXTTY_CLIENT_SHELLS_H

// rextty's bash integration as a file of its own, for a bash it doesn't start (written at start)
static void shell_bash_integration_file(void);
// a shell block's command when it starts something first: its argv as JSON strings, each after a comma
static void shell_launch(Buffer *b, char *argv0, u64 n);
// a new shell's options (after a comma)
static void shell_options(Buffer *b, bool comma);
static void shell_block(Buffer *b, const char *cwd);
// a new tab or split (method) with a shell, in the focused pane's directory
static void shell_new(const char *method, const char *extra);

#endif
