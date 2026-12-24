// What the rest of rextty uses from closing.c (the file says what it does).
#ifndef REXTTY_SESSION_CLOSING_H
#define REXTTY_SESSION_CLOSING_H

// which windows of the session shown a command closes: those that fit every field set
typedef struct
{
    const char *tab_id;      // in this tab
    const char *kept_tab_id; // in any but this one
    const char *block_id;    // this one
    const char *stays_id;    // any but this one
    const Json *layer;       // in this float
    bool ends;               // their buffers end with them, whatever 'hidden' says
} Closing;

// Each says that something is about to close, before anything changed. 0: go on; -1 with an error: an autocmd stopped
// it. force (a command's !): it goes on whatever they say. The autocmds can change the layout: what was found in it
// before is looked for again after.
static s32 closing_windows(const Closing *closing, bool force);
// a tab (NULL: each but kept_id), then its windows
static s32 closing_tabs(const char *tab_id, const char *kept_id, bool force);
static s32 closing_buffer(const char *session_id, const char *block_id, bool force);
static s32 closing_session(const char *session_id, const char *label, bool force);

#endif
