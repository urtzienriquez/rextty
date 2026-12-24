// What the rest of rextty uses from modes.c (the file says what it does).
#ifndef REXTTY_MODES_MODES_H
#define REXTTY_MODES_MODES_H

// what the bar (and with no bar, the corner) says of the mode, in its parts
typedef struct
{
    char mode[48];  // NORMAL, TERMINAL, VISUAL, V-LINE, V-BLOCK or a Rex mode's name
    char keys[64];  // the keys of a sequence so far ("" if none)
    char where[40]; // NORMAL's line of all, and the search's match ("" if not in NORMAL's text)
    u32 color;      // the bar's tint (0: none)
} ModeStatus;

// rextty is modal, like Neovim. NORMAL (rextty starts in it): keys move
// through the focused pane's text and run rextty's keys (space is the leader);
// nothing reaches the program. TERMINAL (i): every key goes to the program but
// ctrl+\ ctrl+n (back to NORMAL) and the keys mapped for every mode.
enum
{
    MODE_NORMAL,
    MODE_TERMINAL
};

static void mode_set(s32 mode);
// the mode is this one now (its autocmds hear of it), and nothing else that mode_set does
static void mode_note(s32 mode);
// one NORMAL command from TERMINAL (:normal with no keys), then TERMINAL again
static void mode_trip_start(void);
static bool mode_trip_on(void);
// a NORMAL command ran (not a move): the trip ends once nothing is left unfinished
static void mode_trip_done(void);
// the trip stays in NORMAL mode
static void mode_trip_stay(void);
// (after a key and from app_tick) a trip whose command is done goes back to TERMINAL
static void mode_trip_check(void);
// "normal" or "terminal": the keymap's mode
static const char *mode_name(void);
// a key in NORMAL mode
static void mode_key(Key k);
// the keys of a sequence that nothing came of
static void mode_replay(KeymapReplay replay);
// the mode's parts; false if there's nothing to say (TERMINAL with no bar)
static bool mode_status_parts(ModeStatus *status);
// the corner's (no bar): the parts in one line, and a zoomed pane
static bool mode_status(char *buf, u64 n, u32 *color);
static void clue_group_set(const char *mode, const char *lhs, const char *name);
static void clue_groups_clear(void);
// the keys so far changed: the clue box shows after a while
static void clue_update(void);
// (from app_tick)
static void clue_tick(f64 now, f64 *wake);
static void clue_draw(void);

#endif
