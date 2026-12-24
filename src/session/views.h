// What the rest of rextty uses from views.c (the file says what it does).
#ifndef REXTTY_SESSION_VIEWS_H
#define REXTTY_SESSION_VIEWS_H

// a window that shows a buffer whose own block is in another window
typedef struct
{
    char block_id[96];  // the block that holds the window's place
    char buffer_id[96]; // the block it shows
    bool leaves;        // it was asked to close, or shows another now: Rex's next view says so
} SecondView;

// the block a second view's label names, NULL for any other label
static const char *view_label_buffer(const char *label);
// the windows of the session that are second views, from its view
static void views_set(const Json *view);
// the buffer the window of a block shows: another's for a second view, else its own
static const char *view_buffer_of(const char *block_id);
static bool view_is_second(const char *block_id);
// a block that shows a buffer in a second window, for a layout sent to Rex
static void view_block(Buffer *b, const char *buffer_id);
// a tab of the session shown has a window on a buffer, its own or a second view
static bool view_tab_shows(const Json *tab, const char *buffer_id);
// second views of a buffer that ended close; one whose buffer is in no window (another client took it out) gets it
static void views_repair(void);
// rextty ends: the windows closed just now go too
static void views_finish(void);
// the window of a buffer to go to: one in the tab shown, else where its own block is
static const char *view_window_of(const char *buffer_id);
// A window closes and its buffer stays in another: true. False: this was its only window, and nothing was done.
static bool view_leave(const char *block_id);
// the focused window shows a buffer, hidden or in other windows (Neovim's :buffer); what it showed is hidden, unless
// another window shows it
static void view_show(const char *buffer_id);
// a buffer in a new window beside the focused one ("horizontal" or "vertical", "after" or "before"), focused
static void view_show_beside(const char *buffer_id, const char *direction, const char *side);
// a buffer in a new tab, after this one
static void view_show_in_tab(const char *buffer_id);
// The buffer's own block comes to a window that is a second view of it (before the window goes to another session):
// the block that is there now.
static const char *view_bring_home(const char *block_id);
static void views_bring_home(const Json *tab);

#endif
