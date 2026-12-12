// What the rest of rextty uses from gui.c (the file says what it does).
#ifndef REXTTY_APPS_GUI_GUI_H
#define REXTTY_APPS_GUI_GUI_H

static void gui_queue_render(void);
static void gui_quit(void);
static void gui_after_events(void);
// a window of its own, attached to a session (NULL: the server's choice); the exit status
static s32 gui_run(const char *name);
// the front end's part of frontend.h (frontend.c calls them)
static void gui_restore_terminal(void);

#endif
