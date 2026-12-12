// What the rest of rextty uses from ui.c (the file says what it does).
#ifndef REXTTY_UI_UI_H
#define REXTTY_UI_UI_H

// Like the minibuffer's (picker.h), these callbacks get a copy of the context they were opened with (at most
// UI_CONTEXT_SIZE bytes).
typedef void (*PromptDone)(void *context, const char *text);           // text NULL if cancelled
typedef void (*SelectDone)(void *context, s32 idx, const char *query); // idx -1: cancelled

enum
{
    UI_CONTEXT_SIZE = 768
};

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
static void prompt_open(const char *label, const char *initial, bool confirm, PromptDone done, const void *context,
                        u64 context_size);
static void ui_pick_session(void);
static s32 ui_select_with(const char **items, s32 n, const PickerOptions *picker_options, SelectDone done,
                          const void *context, u64 context_size);
static s32 ui_select(const char **items, s32 n, const char *prompt, SelectDone done, const void *context,
                     u64 context_size);
static s32 ui_pick_text(const char *text, u64 len, const PickerOptions *o, PickDone done, const void *context,
                        u64 context_size);

#endif
