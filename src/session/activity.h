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
typedef struct
{
    char block_id[96];
    char session_id[96];
    char window_id[96]; // its tab, once a muted tab made it worth looking up (block events don't say)
    char program[64];   // the foreground program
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
} Activity;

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
// a foreground program's name as a person knows it ("claude", not Claude Code's version)
static void activity_program_name(const Json *foreground, char *out, u64 size);
static const char *activity_state_word(const char *block_id);
static void activity_event(const char *session_id, const char *block_id, const char *name, const Json *pl);
// a shell's command ended after took_ms: a desktop notification when it took a while and its pane is out of sight
// (the option notify_command_seconds; Ghostty's notify-on-command-finish)
static void activity_command_finished(const Pane *p, f64 took_ms, bool has_exit_code, s32 exit_code);
// the activity of a tab's program that reports its progress (NULL: none does)
static const Activity *activity_tab_progress_of(const char *window_id);
// the progress a tab's programs report ("42%", "…" busy, "‖ 42%" paused, "✗ 42%" failed), "" if none
static void activity_tab_progress(const char *window_id, char *out, u64 size);
// reports that are stale go (as Ghostty's, after 15 s); *wake: when the next one would
static void activity_tick(f64 now, f64 *wake);
// the visible terminals are seen
static void activity_seen(void);
static void activity_forget_session(const char *session_id);
static void activity_forget_closed(const Json *view);
// how many terminals need you
static s32 activity_attention(void);
static void activity_free(void);
static s32 command_activity(Args *a);
static bool activity_tab_is_muted(const char *window_id);
static bool activity_tab_is_unread(const char *window_id);
static s32 command_tabmute(Args *a);
static s32 command_tabunread(Args *a);

#endif
