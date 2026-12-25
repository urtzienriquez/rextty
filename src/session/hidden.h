// What the rest of rextty uses from hidden.c (the file says what it does).
#ifndef REXTTY_SESSION_HIDDEN_H
#define REXTTY_SESSION_HIDDEN_H

// a hidden pane of the session shown: in no tab, its program running
typedef struct
{
    char block_id[96];
    char label[128]; // Rex's label, the made-up ones too ("shell")
    char name[128];  // its own name (:bufferrename), "" while Rex's made-up one
} HiddenPane;

// a pane, hidden or in any tab, moved into a split beside one that is in a tab (ratio 0: Rex's, half)
typedef struct
{
    const char *block_id, *anchor;
    bool vertical, after;
    f64 ratio;
} HiddenMove;

// a closed session that Rex holds for :undo
typedef struct
{
    char session_id[96];
    bool is_newest; // nothing was closed after it: Rex undoes the newest close first, so only then can it be reached
    f64 left_ms;
} HeldSession;

static void hidden_move(const HiddenMove *move);
static bool hidden_has(const char *block_id);
// a window closes (between view_change_begin and _end): its buffer is hidden, unless another window shows it
static void hidden_take_out(const char *block_id);
// it is in a tab again
static void hidden_remove(const char *block_id);
// its own name, or NULL while it has the one Rex made up
static const char *hidden_name(const char *block_id);
// one block of a session.list_blocks reply is a hidden terminal: true, and what is known of it in out
static bool hidden_from_block(const Json *block, HiddenPane *out);
// the hidden pane focused last, NULL if there is none
static const char *hidden_recent(void);
// ask Rex for a session's hidden panes (the request's id), and wait for the answer: it is the one shown now
static s64 hidden_ask(const char *session_id);
static void hidden_take(s64 request_id);
// the same before a view, not waited for (run: app's view_run, an older answer counts no more)
static void hidden_request(void);
// a block ended: true if it was a hidden pane
static bool hidden_on_closed(const char *block_id);
// the most urgent state of the hidden panes' programs (ACT_), and the pane it is
static s32 hidden_state(const char **block_id);
// a hidden pane in the focused one's place, which is hidden (Neovim's :buffer); with no pane, in a new tab
static void hidden_show(const char *block_id);
// a hidden pane in a split of the focused one
static void hidden_show_beside(const char *block_id, const char *direction, const char *side);
// what the closing commands do: the panes leave their tab, hidden; the session's last visible pane or tab ends, and the
// hidden pane focused last takes its place
static void hidden_close_pane(const char *block_id, bool force);
static void hidden_close_tab(const char *window_id, bool force);
static void hidden_close_others(void);
static void hidden_close_layer(const Json *layer);
// end a pane, visible or hidden (ask: a hidden one with a program running asks first); -1 with an error
static s32 hidden_delete(const char *session_id, const char *block_id, bool ask);
// a buffer ends (force: as closing_buffer's); whether that needs a question first (:undo can't bring it back)
static s32 hidden_end(const char *session_id, const char *block_id, bool force);
static bool hidden_end_asks(const char *session_id, const char *block_id);
// Rex holds a close it can undo: :undo takes it and the panes hidden in their order
// (session_id, label: the session closed; "": a window, tab or buffer)
static void hidden_note_close(const char *session_id, const char *label);
// a session of this label was closed here and Rex still holds it, its programs running
static bool hidden_held_session(const char *label, HeldSession *out);
// it ended for good: nothing to undo
static void hidden_forget_close(const char *session_id);
// put back what was hidden last; false: a close of Rex's came after it, or nothing was hidden
static bool hidden_undo(void);
static void hidden_free(void);
static s32 command_bdelete(Args *a);
static s32 command_sbuffer(Args *a);
static s32 command_bnext(Args *a);
static s32 command_bprevious(Args *a);

#endif
