// What the rest of rextty uses from activity.c (the file says what it does).
#ifndef REXTTY_SESSION_ACTIVITY_H
#define REXTTY_SESSION_ACTIVITY_H

// a terminal's activity, from the status its programs report (OSC 7501) and bells
enum
{
    ACT_IDLE,
    ACT_DONE,
    ACT_WORKING,
    ACT_ERROR,
    ACT_BLOCKED
};
// how far a program says it is (OSC 9;4, Rex's progress_report)
typedef enum
{
    PROGRESS_NONE,
    PROGRESS_SET,           // progress is a percentage
    PROGRESS_INDETERMINATE, // busy, how far unknown
    PROGRESS_PAUSE,
    PROGRESS_ERROR,
} ProgressState;

typedef struct
{
    char id[48];
    s32 state;
    char app[48];
    char msg[160];
    char kind[16]; // what a blocked program waits for: permission, question, auth (or nothing said)
} ActivityRecord;
typedef struct Activity
{
    char block_id[96];
    char session_id[96];
    char window_id[96]; // its tab, once a muted tab made it worth looking up (block events don't say)
    char program[64];   // the foreground program
    char agent[32];     // the agent in front (watch_agent_name; "": none)
    Watch watch;        // what is seen of an agent that reports nothing
    char reporter[48];  // who reported last (activity_who): agent_changed names it when it leaves, its records gone
    f64 told_at;        // when a program's own notification (OSC 9, 777) was last shown
    char cwd[512];
    ActivityRecord rec[6];
    s32 record_count;
    s32 state;      // the records folded: blocked > error > working > done > idle
    bool bell;      // rang while out of sight
    bool attention; // changed while out of sight (done, error, blocked)
    f64 at;         // when it last changed
    bool exited;    // its program ended (Rex's child_exited), with this code
    s32 exit_code;
    ProgressState progress_state;
    s32 progress;    // percent, -1 if the program didn't say
    f64 progress_at; // when it last said (a report goes after PROGRESS_STALE_MS without another)
    bool unseen;     // done or failed since its pane last had the focus in TERMINAL mode: its marks stay until it has
    // its session's name and its tab, 1 for the first (0: not known yet), from its session's view: the shown session's
    // as it changes, another's asked for (activity_session_changed)
    char session_label[64];
    s32 tab_position;
} Activity;

// another session whose agents need you, as the bar shows it beside the session's name
typedef struct
{
    char session_id[96];
    char label[64];
    s32 state;         // the most urgent shown state of its terminals that need you (activity_urgency)
    s32 count;         // how many are in that state
    char block_id[96]; // the first of them: where a click goes
} ActivitySession;

// a tab muted (no bells, marks or notifications from it) or marked unread (• until it is shown again), for this run
typedef struct
{
    char window_id[96];
    char session_id[96]; // (its session's: the mark goes when that session's view no longer has the tab)
    bool muted;
    bool unread;
    bool left; // (unread: the tab was out of sight since it was marked; shown again, the mark goes)
} TabMark;

static const Activity *activity_get(const char *block_id);
// a program there reports its status by this name (Rex keeps the reports: known after attaching again too)
static bool activity_reports_as(const char *block_id, const char *app_name);
// who reports a terminal's state: the program's name it gives, else the foreground program's ("" if neither)
static const char *activity_who(const Activity *a);
// What the marks show of a terminal (activity_marks): ACT_WORKING, ACT_BLOCKED, or ACT_DONE and ACT_ERROR until its
// pane has the focus; else ACT_IDLE
static s32 activity_shown_state(const Activity *a);
// you see what the pane's agent says: it has the focus, in TERMINAL mode (in NORMAL mode the view stays where you put
// it)
static bool activity_is_seen(const char *block_id);
// a shown state that asks something of you: waiting for you, done or failed (not working: it is busy on its own)
static bool activity_needs_you(s32 state);
// a state's mark: ? waiting, ✓ done, ✗ failed, ✻ working ("" idle)
static const char *activity_state_mark(s32 state);
// a session's agents by state, the most urgent first ("? 1  ✻ 2"; "" for none)
static void activity_session_marks(const char *session_id, char *out, u64 size);
// how much a shown state asks of you, to pick among several: waiting for you, then done or failed, then working
static s32 activity_urgency(s32 state);
// the most urgent shown state of a tab of the session shown (ACT_IDLE: none)
static s32 activity_tab_state(const char *window_id);
// the other sessions with agents that need you, the most urgent first, then by name; at most max
static s32 activity_sessions(ActivitySession *out, s32 max);
// ask every pane of every session what its programs last reported (at attach: rextty may have started since)
static void activity_fetch(void);
// another session's view changed: its closed panes' records go and the others' tabs are known again
static void activity_session_changed(const char *session_id);
// a foreground program's name as a person knows it ("claude", not Claude Code's version)
static void activity_program_name(const Json *foreground, char *out, u64 size);
static const char *activity_state_word(const char *block_id);
static void activity_event(const char *session_id, const char *block_id, const char *name, const Json *pl);
// a shell's command ended after took_ms: a desktop notification when it took a while and its pane is out of sight
// (the option notify_command_seconds; Ghostty's notify-on-command-finish)
static void activity_command_finished(const Pane *pane, f64 took_ms, bool has_exit_code, s32 exit_code);
// the activity of a tab's program that reports its progress (NULL: none does)
static const Activity *activity_tab_progress_of(const char *window_id);
// the progress a tab's programs report ("42%", "…" busy, "‖ 42%" paused, "✗ 42%" failed), "" if none
static void activity_tab_progress(const char *window_id, char *out, u64 size);
// the working marks' turn (activity_tick moves it while one is shown)
static s32 activity_spin_frame(void);
// reports that are stale go (as Ghostty's, after 15 s), working marks turn; *wake: when the next one would
static void activity_tick(f64 now, f64 *wake);
// the visible terminals are seen (bells and marks go), and the focused one's agent's end, in TERMINAL mode
static void activity_seen(void);
// you say you saw that its agent is done or failed (:redraw, in NORMAL mode)
static void activity_mark_seen(const char *block_id);
static void activity_forget_session(const char *session_id);
static void activity_forget_closed(const Json *view);
// a pane ended
static void activity_forget_pane(const char *block_id);
// how many terminals need you
static s32 activity_attention(void);
static void activity_free(void);
static s32 command_activity(Args *a);
// the focus to the next (previous) agent that needs you, in every session: waiting first, then done and failed, by
// session name and tab; past the last, the first again
static s32 command_activitynext(Args *a);
static s32 command_activityprevious(Args *a);
static bool activity_tab_is_muted(const char *window_id);
static bool activity_tab_is_unread(const char *window_id);
static s32 command_tabmute(Args *a);
static s32 command_tabunread(Args *a);

#endif
