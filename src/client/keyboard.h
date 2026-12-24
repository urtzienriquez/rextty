// What the rest of rextty uses from keyboard.c (the file says what it does).
#ifndef REXTTY_CLIENT_KEYBOARD_H
#define REXTTY_CLIENT_KEYBOARD_H

static void key_flush_forward(void);
// the key being handled was typed (app_pass_key can pass it)
static bool app_key_held(void);
// (from a key's action) give the key to the focused program after all
static bool app_pass_key(void);
static bool key_focused_runs_vim(void);
// a key press, and its bytes for the pane
static void app_key(Key k, const u8 *raw, u64 len);
static void app_release(Key k, const u8 *raw, u64 len);
// (from app_tick) the keys of a sequence that waited long enough
static void key_tick(f64 now, f64 *wake);
// Keys as if typed, in Neovim's notation ("<leader>ff", "3k"), in the mode rextty is in (Neovim's feedkeys); with a
// mapping's own words, <Cmd>LINE<CR>, <Plug>(NORMAL command) and <Nop>. The first unmapped_count of them have their
// built-in meaning, whatever is mapped (INT32_MAX: all of them).
static s32 key_feed(const char *text, u64 n, s32 unmapped_count);
// keys are being fed: what follows a command may be in the same mapping
static bool key_is_fed(void);
// the key text starts with, and its length
static u64 key_feed_next(const char *text, u64 n, Key *key);
// <Plug>(name) at the start of text: its length and the name; 0 if it isn't one
static u64 key_plug_name(const char *text, u64 n, char *name, u64 size);
// bytes for the focused pane (not keys)
static void app_forward(const u8 *raw, u64 len);
// a report to the focused program (focus, a modifier alone): it doesn't scroll the pane to the bottom
static void app_report(const u8 *raw, u64 len);
// text (typed by an input method, pasted)
static void app_text(const char *s, u64 n);
static void app_paste_line(const char *text, u64 size);
// the prompt or the minibuffer has the keys
// Text pasted for the focused pane's program, as it asked (bracketed or not). Lines for a program that didn't ask
// for bracketed paste are asked about first (the option paste_protection).
static void app_paste(const char *text, u64 size);
static bool app_modal(void);

#endif
