// What the rest of rextty uses from bufferplugin.c (the file says what it does).
#ifndef REXTTY_COMMANDS_PANEPLUGIN_H
#define REXTTY_COMMANDS_PANEPLUGIN_H

// a pane's buffertype: "help", "tutor", else its program ("": not known yet)
static void buffertype_of(const Pane *pane, char *out, u64 size);
// the focused pane's buffertype changed: its own keys go, and its bufferplugins run (call it whenever that may be)
static void bufferplugin_update(void);
// the config is read again: every pane's bufferplugins run again
static void bufferplugin_forget(void);

#endif
