// A pane: one Rex terminal block, mirrored locally with libghostty-vt.
//
// Its data stream (/api/data, rex.data.terminal.v1) starts with a Ghostty
// snapshot of the terminal, then carries the program's raw output with Rex's
// own records (resize, child exited) inside APC sequences.
#ifndef REXTTY_PANE_H
#define REXTTY_PANE_H

typedef enum
{
    PANE_CONNECTING, // waiting for WELCOME
    PANE_SNAPSHOT,   // buffering the snapshot until FINISH
    PANE_LIVE,       // mirror up to date, live output
    PANE_CLOSED,     // stream gone
} PaneState;

// where a link is in a terminal (pane_link_find)
typedef struct
{
    bool is_osc8;       // a link a program made (OSC 8), not text that reads as one
    s32 x0, y0, x1, y1; // its first and last cell (y as the tag counts)
} PaneLinkSpan;

// where zt, zz and zb put the cursor's row in a window (viewport_update)
typedef enum
{
    VIEWPORT_KEEP, // where it is, as long as it is shown
    VIEWPORT_TOP,
    VIEWPORT_MIDDLE,
    VIEWPORT_BOTTOM
} ViewportPut;

// a row of a window: the first of the cells it shows (row * columns + column of the terminal's view), and how many
typedef struct
{
    s32 start, count;
} ViewportRow;

typedef struct
{
    s32 w, h, columns, rows;
    u64 offset;
    s64 cursor; // (-1: not in the view)
} ViewportKey;

enum
{
    PLACE_BEFORE = 32,
    PLACE_AFTER = 32
};

// the text a window's NORMAL cursor was on before a resize (modes/normal_place.c)
typedef struct
{
    f64 until;                // looked for in the pane's output until then (0: nothing to look for)
    u32 text[PLACE_AFTER];    // from the cursor on, blanks left out
    u32 before[PLACE_BEFORE]; // and before it, the nearest first
    s32 count, before_count;
    s32 from_end;          // how many characters there were from the cursor to the end
    s32 x, y;              // where it is
    s32 view_row;          // rows below the top of the view (negative: above it)
    s32 rows_below, width; // rows from it to the end, and the columns there were
    bool at_bottom, found;
    bool due; // output came: look before the next frame
} PlaceText;

typedef struct Pane
{
    Arena *arena;        // the pane's own: the Pane itself and its image list
    char block_id[96];   // the block that holds its place in the layout
    char buffer_id[96];  // the block it shows: another one for a second view (session/views.c), which has no stream
    s32 number;          // what :ls shows and :b takes, its session's own (pane_number_new)
    u64 gen;             // unique: identifies the pane in async replies
    bool ticket_pending; // a data.connect is in flight
    u64 focus_order;     // greater: focused later (0: not since rextty attached); see pane_to_focus
    bool kept;           // of the session shown before (app.kept_panes): its output shows and tells nothing
    bool opens_later;    // in a tab not shown: its stream waits for the shown panes' (pane_open_next)
    f64 retry_at;        // when to reopen a dropped stream (0: no plan)
    f64 hold_since;      // when its synchronized update (2026) began
    bool mark_on;        // without the focus: its cursor's row is marked (pane_cursor_mark), row mark_y
    s32 mark_y;
    f64 mark_moved_at; // since when it is to move (0: it isn't)
    char title[256];   // the program's title (OSC 0/2), via block events
    WebSocket ws;
    PaneState state;
    u64 nonce;      // tags Rex's own APC records
    Buffer pre;     // a record split across chunks
    Buffer waiting; // output that came and isn't taken yet, from waiting_at on (pane_take)
    u64 waiting_at;
    GhosttyTerminal term; // the mirror (NULL until the snapshot's READY)
    // The snapshot, kept until its history is restored (pane_history_restore; decoder NULL: nothing waits): its bytes,
    // how many are whole records, how many the decoder has read, and whether READY and FINISH came.
    Buffer snapshot;
    u64 snapshot_whole, snapshot_read;
    bool snapshot_ready, snapshot_finished;
    GhosttySnapshotDecoder snapshot_decoder;
    GhosttyRenderState rs;
    GhosttyRenderStateRowIterator rows;
    GhosttyRenderStateRowCells cells;
    bool exited;
    s32 exit_code;
    // where it's drawn (cells), and the size we asked Rex for (asked_w: its terminal's columns, which can be more than
    // w: pane_columns_wanted)
    s32 x, y, w, h;
    s32 asked_w, asked_h;
    // A buffer in several windows has the largest one's size. How much of it doesn't fit in this one, and what this one
    // shows (viewport.c; no rows: the window has the terminal's size): the cells of each row, the rows above the first
    // shown, those with text, the terminal's columns, and what it was made from.
    s32 rows_cut, columns_cut;
    ViewportRow *view_rows;
    s32 view_row_count, view_row_capacity;
    s32 rows_above, view_rows_used, view_columns, columns_left;
    ViewportKey view_key;
    ViewportPut view_put;           // where the cursor's row goes in the next frame
    s32 asked_cell_w, asked_cell_h; // (pixels: the cell size sent with it)
    f64 resized_at;                 // when its width last changed (a border moved): see pane_columns_wanted
    bool owned;
    bool lost;        // another client took it: ours again only when we're used
    u64 output_count; // moves with every output: a look at the screen is worth it (watch.c)
    bool dirty;       // new output since the last frame
    // the shell's last prompt mark (OSC 133): at its prompt (A, B, P; not C, D), and whether it redraws only the
    // prompt's last line on a resize (A with redraw=last: bash). See pane_prompt_clear_line.
    bool at_prompt;
    u32 commands_run; // commands begun (OSC 133 C): each one ends a command line
    // the command line's length and cursor, in characters, as rextty's zsh integration says (OSC 7701; line_known
    // false: not said since the last prompt)
    s32 line_chars, line_cursor;
    bool line_known;
    bool shell_edits; // the shell at this prompt takes rextty's changes in one step (OSC 7701;E in its prompt)
    f64 command_at;   // when the command running began (OSC 133 C; 0: none)
    // (the window's scrollbar: where the view was, and when it last moved)
    u64 view_offset_seen;
    f64 view_moved_at;
    bool prompt_redraw_last;
    u8 mark_tail[128]; // the last output's end: a mark cut there ("\e]133;D;127") is seen with what follows
    u64 mark_tail_size;
    // a size sent to bash at its prompt: the next waits for bash's redraw (the output after its record), or till
    // this moment (0: nothing waits). See pane_send_resize.
    f64 resize_redraw_until;
    bool resize_applied; // its record came: the next output is the redraw
    u64 zip_activity;    // libghostty's activity token when we last looked
    s32 fails;           // streams in a row that ended before going live (retry backoff)
    f64 zip_at;          // when to compress the history (0: nothing to do)
    bool redraw;         // draw all of it next frame (NORMAL mode's highlights moved)
    bool dimmed;         // drawn dimmed (not the focused pane) last time
    bool seen;           // still in the view (cleared while re-reading it)
    // NORMAL mode's place in it while another pane has the focus (modes/normal_place.c), as a Neovim window keeps its
    // cursor: its cursor on its text (NULL: none, or it was on the program's: normal_follow), and the column j and k
    // keep. Its view stays where it was: libghostty keeps a view in the scrollback on its text.
    bool normal_kept;
    GhosttyTrackedGridRef normal_cursor;
    bool normal_follow;
    bool normal_bottom; // on the last line after G, as output comes (normal_cursor_to_bottom)
    s32 normal_want_x;
    s32 visual_mode;       // its last selection (from '< to '>, for gv): V_CHAR, V_LINE or V_BLOCK (0: none yet)
    bool visual_to_end;    // a block to each line's end ($)
    PlaceText normal_text; // the text its cursor was on, for a while after a resize
    // the rows there were, and the scrollback's last one: fewer now and that one gone, the program cleared them
    s32 normal_rows;
    GhosttyTrackedGridRef normal_history;
    GhosttyTerminalScreen normal_screen; // the screen it was on: on the other one the place isn't there
    s32 z;                               // 0 in the layout, 1+ in a floating layer (front: higher)
    bool in_other_tab; // in a tab not shown: kept, at no size, so going back to it needs no new stream
    // its images (see images.h), re-read when the render state's list changes
    GhosttyRenderStateImageIterator img_it;
    struct PaneImage *imgs; // (in the pane's arena: emptied, never given back, so it doesn't grow again)
    s32 image_count, image_capacity;
    u64 imgs_gen;
    u64 images_stored; // what the terminal's image storage said last (pane_images_limit)
    bool imgs_read;
} Pane;

// a window on a buffer (the same id twice, or a second view's)
static Pane *pane_new(const char *block_id, const char *buffer_id);
static bool pane_is_second(const Pane *pane);
// a second window on a buffer shows what the buffer's own window has, and goes on with it
static void pane_follow(Pane *pane, const Pane *own);
static void pane_live(Pane *pane, const u8 *d, u64 n);
static void pane_free(Pane *pane);
// open the data stream with a ticket (base64url). 0, or -1 with err.
static s32 pane_open(Pane *pane, RexAddress *address, const char *ticket);
// whether row y (counted as tag says) continues on the row under it
static bool pane_row_wraps(GhosttyTerminal term, GhosttyPointTag tag, s32 y);
static f64 pane_compress(Pane *pane, f64 now, f64 stop, bool *finished);
// the history still to be restored goes (all of it is in, the stream was cut short, or the mirror is going)
static void pane_history_drop(Pane *pane);
// its history is still coming, or being restored
static bool pane_history_pending(const Pane *pane);
// restore more of it until the time is `stop`; true when there is more to do now
static bool pane_history_restore(Pane *pane, f64 stop);
// restore all that has come (before something that needs it)
static void pane_history_finish(Pane *pane);
// the stream is readable: read and apply what arrived. -1 when it ended.
static s32 pane_on_readable(Pane *pane);
// the link at a cell (its OSC 8 link, or an http(s) link in the text around it); false if none
// The link at a cell of a terminal (y counted as tag says): the cell's OSC 8 link, or else an http or https link in
// the text around it, followed across wrapped rows. False if none.
static bool pane_url_at(GhosttyTerminal term, GhosttyPointTag tag, s32 x, s32 y, char *buf, u64 size);
// the same, and (span not NULL) where the link is
static bool pane_link_find(GhosttyTerminal term, GhosttyPointTag tag, s32 x, s32 y, char *buf, u64 size,
                           PaneLinkSpan *span);
// a cell has this OSC 8 link (a link on several rows can have other text beside it, inside its span)
static bool pane_cell_has_uri(GhosttyTerminal term, GhosttyPointTag tag, s32 x, s32 y, const char *uri);

#endif
