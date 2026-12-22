// What the rest of rextty uses from ui.c (the file says what it does).
#ifndef REXTTY_UI_UI_H
#define REXTTY_UI_UI_H

// how a message looks (messages.c): plain, a warning, or an error
typedef enum
{
    MESSAGE_INFO,
    MESSAGE_WARN,
    MESSAGE_ERROR,
} MessageLevel;

static void notify(bool error, const char *fmt, ...);
static void notify_warning(const char *fmt, ...);
// the waiting error (base/errors.h), as an error message
static void notify_failure(const char *prefix);
// a line of text (or a y/n question) in the minibuffer
static void prompt_open(const char *label, const char *initial, bool confirm, PickDone done, const void *context,
                        u64 context_size);
static void ui_pick_session(void);
// :messages [clear]: the messages so far, the last first
static s32 command_messages(Args *a);
static s32 ui_pick_text(const char *text, u64 len, const PickerOptions *o, PickDone done, const void *context,
                        u64 context_size);

#endif
