// What the rest of rextty uses from tutor.c (the file says what it does).
#ifndef REXTTY_HELP_TUTOR_H
#define REXTTY_HELP_TUTOR_H

static bool tutor_pane_is(const Pane *pane);
static HelpReader *tutor_reader(void);
// something happened that an exercise may wait for: a command ran (its name), an event (session_changed), "yanked";
// a NORMAL command ran (its name)
static void tutor_note(const char *event);
static void tutor_note_normal(const char *name);
// the view changed: the tutor's pane may be in it now
static void tutor_on_view(void);
static s32 command_tutor(Args *a);
static void tutor_complete(void);

#endif
