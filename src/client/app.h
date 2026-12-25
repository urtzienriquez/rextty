// The attached client's state: one global, `app`, made of the modules' own state (the options,
// the minibuffer, the activity of every terminal). Single-threaded: everything runs on the
// event loop.
#ifndef REXTTY_CLIENT_APP_H
#define REXTTY_CLIENT_APP_H

#define SHELL_FLAVOR "com.superlogical.terminal.shell"
#define TERMINAL_CREATOR "com.superlogical.terminal"

// another session's agents beside the session's name in the bar (draw_activity_sessions): its columns, and the pane a
// click goes to
typedef struct
{
    s32 x, w;
    char session_id[96];
    char block_id[96];
} BarSession;

typedef struct
{
    Arena *arena; // app_arena()
    Rex rex;
    char session_id[96];
    char session_label[128];
    char own_block_id[96]; // rextty --tui in a pane of Rex: that pane ($REX_BLOCK), never shown (it would draw itself)
    Json *view;
    Tab *tabs; // (in the view's arena)
    s32 tab_count;
    char active_tab[96];
    f64 hold_until;    // what is shown stays on screen till then, or till the session switched to has its focused pane
                       // and the help (or the tutor) being opened its text
    bool switch_shown; // (a view or a snapshot came since: the next frame shows it)
    f64 switch_at;     // when a focus or tab change was asked of Rex (0: none waits): view_switch_note logs its stages
    // The focus moves here at once and Rex is told (view_focus): the requests not answered yet, the revision of the
    // last one answered (a view older than it still has the focus where it was), and whether a view had another focus
    // meanwhile (Rex is asked again once all are answered). focus_run: a session's requests, told from the next one's.
    s32 focus_pending;
    s64 focus_revision;
    bool focus_unsure;
    u32 focus_run;
    u64 focus_count; // the focus changes so far (Pane.focus_order, UsedBuffer.order)
    // A key :windownavigate gave to a Neovim: which pane, and until when it may hand the focus back (OSC 7701;F=left);
    // hand_back: the direction it gave, + 1, until app_tick moves the focus.
    u64 navigate_gen;
    f64 navigate_until;
    s32 hand_back;
    // A program that had a window's place ended (OSC 7701;Q, shell_send_new): its pane, and the end of the id of the
    // buffer it gives the place back to, until app_tick shows that one.
    u64 ended_gen;
    char ended_for[SHELL_PLACE_ID + 1];
    s32 ended_code;          // (its exit code)
    f64 type_at_focus_until; // an editor is opening (:edit): TERMINAL mode when it gets the focus, if by then
    char previous_tab[96];   // the tab shown before it, in this session (:tabnext #, g<Tab>)
    char focused[96];        // the block that holds the focused window's place
    char focused_buffer[96]; // the one the window shows: another for a second view (session/views.c)
    Pane **panes;
    // The panes of the session shown before this one, their terminals kept up to date (rextty stays attached to it), so
    // that going back shows them at once (session_switch). Nothing finds them but the loops that read the streams.
    Pane **kept_panes;
    s32 kept_count, kept_capacity;
    char kept_session_id[96];  // ("": none kept)
    char previous_session[96]; // the session shown before this one (:session #; the first choice of :sessions)
    // the buffers that had the focus, of every session (targets.c): a session's panes go when two others are shown
    UsedBuffer *used_buffers;
    s32 used_buffer_count, used_buffer_capacity;
    PaneInputQueue *input_queues; // (in app_arena(); their parts on the heap, freed when a queue is done)
    s32 input_queue_count, input_queue_capacity;
    s32 pane_count, pane_capacity;
    s32 last_pane_number; // given to a pane of this session (one that ended keeps its own, as Neovim's buffers)
    HiddenPane *hidden;   // the panes in no tab (hidden.c); their terminals are among the panes, as another tab's
    s32 hidden_count, hidden_capacity;
    SecondView *second_views; // the windows that show a buffer another window has (views.c)
    s32 second_view_count, second_view_capacity;
    bool hidden_coming; // the last tab went: a hidden pane is getting one
    u64 next_gen;
    Divider *divs;
    s32 divider_count, divider_capacity;
    Title *titles;
    s32 title_count, title_capacity;
    Screen scr;
    s32 cols, rows, cell_w, cell_h;
    s32 top, height;   // the panes' area (rows)
    f64 compressed_at; // when a tick last had time to compress panes' history
    bool trim_due;     // a pane's history was compressed: its memory goes back to the system after the last one
    bool layout_dirty, bar_dirty;
    bool borders_dirty; // the borders only: the focus moved, and the layout is the same
    bool view_pending, view_again;
    s32 view_changes;      // session_calls between view_change_begin and _end: nested so deep
    s32 view_change_count; // those not answered yet
    u32 view_run;          // the last view asked for (an answer to one before it counts no more)
    Key swallow_release;   // a key we used whose kitty release must not reach the pane
    bool send_next_key;    // :buffersend with no text: the next key goes to the focused pane as it is
    bool had_windows, made_window;
    bool quit, stopping;
    bool session_ended; // Rex said the session shown ended, and no other is shown yet (session_gone couldn't ask)
    char exit_msg[256];
    f64 last_ping;
    bool in_paste;
    Buffer pending_in;    // (tui.c: input cut off mid-sequence)
    Buffer paste;         // (tui.c: a paste being read, for paste_protection; heap, freed when it is given on)
    Buffer paste_waiting; // a paste waiting for the answer to its question (heap, freed then)
    // mouse
    u64 drag_pane_gen;                    // a button went down in this pane (0: none)
    s32 click_x, click_y;                 // where, on the screen
    bool click_plain;                     // the left button, without a modifier
    s32 drag_div;                         // dragging this divider (-1: none)
    char drag_before[96], drag_after[96]; // its sides (the dividers are rebuilt by every relayout)
    s32 tab_x[32], tab_w[32], bar_tab_count;
    ProgressState tab_progress_state[32]; // each tab's program's progress (draw_tab_progress), for the window's bar
    s32 tab_progress[32];                 // (percent, -1 unsaid)
    BarSession bar_sessions[16];          // the other sessions with agents the bar shows, where to click
    s32 bar_session_count;
    // the bar's message
    char message[512];
    MessageLevel message_level;
    s32 message_agent;           // an agent's notice ("claude · needs permission in …"): its ACT_ state; 0 a message
    char message_agent_word[48]; // what it says of the agent ("needs permission", "done", "failed")
    f64 message_until;
    f64 pane_sizes_at; // just started: the panes' sizes go to Rex then (0: at once; WINDOW_SETTLE_MS)
    f64 sizes_until;   // the panes' sizes show until then (a resize: draw_sizes_show)
    Options opt;
    Theme theme; // the colours shown (when theme_on: else the host terminal's)
    bool theme_on;
    s32 scheme; // the desktop's (or the host terminal's) light or dark: 1 dark, 2 light, 0 not known
    Picker pick;
    s32 cursor_x, cursor_y; // the minibuffer's cursor or copy mode's (-1: the focused pane's)
    bool cursor_block;      // copy mode's: a block (else a bar)
    // Lua user commands: name -> function
    UserCommand *user_commands; // (in the config arena)
    s32 user_command_count, user_command_capacity;
    // activity of every terminal on the server
    Activity *activities;
    s32 activity_count, activity_capacity;
    TabMark *tab_marks; // muted and unread tabs (activity.c)
    s32 tab_mark_count, tab_mark_capacity;
    char host_title[400]; // the title we last set
    // work for the main loop (not from inside a reply)
    char defer_session[96], defer_block[96];
    // focus history: Navigate Back's cursor, and the places Forward goes back to
    s64 history_cursor;      // where focus_history.reverse stopped (a number from Rex)
    bool has_history_cursor; // (else: back from where focus is now)
    HistoryPlace hist_fwd[32];
    s32 history_forward_count;
    bool hist_moving; // focus is moving because of history
    // floating layers of the active window, for drawing
    FloatLayer floats[8];
    s32 float_count;
    // boxes drawn over everything this frame (a message, the clue box): images stay out of them
    OverlayBox overlays[4];
    s32 overlay_count;
    // the connection
    bool reconnecting;
    bool attaching; // bootstrap's tickets are being used: relayout asks for none yet
    f64 reconnect_at;
    s32 mode;    // MODE_NORMAL or MODE_TERMINAL
    f64 clue_at; // when the clue box shows (0: nothing waiting)
    bool clue_on;
    bool zoomed;             // the active window shows one pane zoomed
    s32 minimized_count;     // the active tab's minimized floating panes
    ClipboardCopy clipboard; // a program's copy being read (clipboard.c)
    bool reload_pending;     // reload-config, asked for from inside Lua
    s32 reconnect_tries;
    ServerProbe reconnect_probe; // whether the server on another machine answers again
    ServerProbe switch_probe;    // whether the one asked for with :server does (servers_tick goes there)
    char switch_server[512];
} App;

static App app;

static Arena *app_arena(void);

#endif
