// What the rest of rextty uses from watch.c (the file says what it does).
#ifndef REXTTY_SESSION_WATCH_H
#define REXTTY_SESSION_WATCH_H

typedef struct Activity Activity; // (activity.h: it holds its Watch)

// what a screen asks of you
typedef enum
{
    WATCH_ASKS_NOTHING,
    WATCH_ASKS_PERMISSION,
    WATCH_ASKS_QUESTION,
} WatchAsks;

// how an agent's screen has moved, look after look
typedef struct
{
    u64 screen_hash;  // the screen at the last look (has_screen: there was one)
    u64 output_count; // its pane's, when the last look was asked for (Pane.output_count)
    f64 look_at;      // when to look next
    f64 asked_at;     // Rex was asked for the screen then (0: no look under way)
    f64 looked_at;    // the last look
    f64 moved_at;     // the last look that found the screen changed
    f64 touched_at;   // when a key, a paste or a new size last went to it: what changes then isn't its work
    f64 started_at;   // when the agent came to the front (0: it was there when rextty attached)
    s32 looks;        // how many
    s32 moving;       // looks in a row that found it changed by itself
    bool has_screen;  // (see screen_hash)
    bool unsettled;   // it moved since it was last found still
    bool title_asks;  // its title says it waits for you
    WatchAsks screen_asks;
} Watch;

// the agent a process is (Rex's "foreground", or one of its "ancestors"), by the name people know it by, in out;
// false: none that is known (the table in watch.c and the option activity_agents)
static bool watch_agent_name(const Json *process, char *out, u64 size);
// the program in front of a's terminal changed (Rex's process_changed)
static void watch_on_process(Activity *a, const Json *payload);
// its title changed
static void watch_on_title(Activity *a, const char *title);
// something was sent to a terminal, or its size changed
static void watch_on_touched(const char *block_id);
// what was seen goes: its program speaks for itself, or ended
static void watch_forget(Activity *a);
// the looks that are due; *wake: when the next one is
static void watch_tick(f64 now, f64 *wake);

#endif
