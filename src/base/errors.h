// Errors as values. A function that finds an error records it with fail() and returns a value
// the code after it can use (0, false, NULL); only the first error is kept until it is taken.
// The place that reports it takes it: take_error() (into a buffer), or notify_failure() (the
// message box, ui/ui.c). Each thing the user or Rex starts (a command, an action, a call from
// Lua) begins with clear_error(), so an error nobody took can't hide the next one.
#ifndef REXTTY_ERRORS_H
#define REXTTY_ERRORS_H

// record an error, as printf does (kept only if none is waiting)
static void fail(const char *format, ...);
// put context before the waiting error's message ("sessionclose: " + message)
static void prefix_error(const char *format, ...);
// text starts with "name: "
static bool error_names_in(const char *text, const char *name);
// the waiting error's message starts with "name: "
static bool error_names(const char *name);
// the waiting error's message ("" if none), without taking it
static const char *error_message(void);
// take the waiting error into text (and forget it); false if there was none
static bool take_error(char *text, u64 size);
// forget any waiting error
static void clear_error(void);

#endif
