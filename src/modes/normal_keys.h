// What the rest of rextty uses from normal_keys.c (the file says what it does).
#ifndef REXTTY_MODES_NORMAL_KEYS_H
#define REXTTY_MODES_NORMAL_KEYS_H

// the user's mappings' mode NORMAL is in: "normal", "visual" (selecting) or "operator" (after y, d...)
static const char *normal_mode_word(void);
// these keys are a command of the text side's, or a count, and don't begin a longer one
static bool normal_keys_run(const Key *keys, s32 count);
// the NORMAL command these (normalized) keys run by default in this mode, else NULL
static const char *normal_default_of(const char *mode, const Key *keys, s32 count);
// a mapping's <Plug>(name): the NORMAL command, with the count and the operator typed before it
static void normal_run_plug(const char *name);
// around a function or a command line that a mapping runs after an operator: the operator, and then what they
// selected is what it applies to, as Neovim's own text objects
static s32 normal_operator_take(void);
static void normal_operator_apply(s32 op);
// a count, an operator, a sequence or f/t waiting
static bool normal_busy(void);
// the text side is in the middle of keys that no mapping can change: a sequence, the character of f, a 0 in a count
static bool normal_takes_key(Key k);
// a selection is on (visual mode)
static bool normal_selecting(void);
// the count typed, with nothing after it yet (0: none): a key of the keymap's takes it (3gt), else the text side
static s32 normal_count_alone(void);
static void normal_count_drop(void);
// the operator, the selection, the highlights away
static void normal_escape(void);
// the clue box: the keys after what's typed so far, in the mode copy is in
// the keys typed so far (0: none) and the mode (n v o)
static s32 normal_pending(Key *seq, s32 max, char *mode);
// the key typed waits for a mark's name (m: setting is true; ' and `: going to it)
static bool normal_waits_for_mark(bool *setting);
static void normal_each_binding(char mode, ClueFn fn, void *context);
// NORMAL mode: on the focused pane
static void normal_sync(void);
// NORMAL mode leaves its pane for another one; true when that ends it (it was only the wheel's)
static bool normal_leave_pane(void);
// true if it took it
static bool normal_key(Key k);
// the wheel over the copy pane
static void normal_wheel(s32 lines);
static bool normal_on_pane(const Pane *pane);
// how many of its last rows the prompt of a search being typed covers
static s32 normal_rows_covered(const Pane *pane);
// the focused pane's program was given a key: if it moves its cursor by then, NORMAL mode's goes with it
static void normal_follow_answer(f64 until);
// NORMAL mode: output doesn't scroll the pane  // the focused Neovim
static void normal_on_output(Pane *pane, bool done);
// the / prompt (? backward)
static void normal_search_start(bool backward);

#endif
