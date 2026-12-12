// What the rest of rextty uses from paneplugin.c (the file says what it does).
#ifndef REXTTY_COMMANDS_PANEPLUGIN_H
#define REXTTY_COMMANDS_PANEPLUGIN_H

// a pane's panetype: "help", "tutor", else its program ("": not known yet)
static void panetype_of(const Pane *p, char *out, u64 size);
// the focused pane's panetype changed: its own keys go, and its paneplugins run (call it whenever that may be)
static void paneplugin_update(void);
// the config is read again: every pane's paneplugins run again
static void paneplugin_forget(void);

#endif
