// What the rest of rextty uses from pane_input.c (the file says what it does).
#ifndef REXTTY_CLIENT_PANE_INPUT_H
#define REXTTY_CLIENT_PANE_INPUT_H

// a pane's input waiting to go: parts of Rex's input method, one call in flight
typedef struct
{
    char session_id[96], block_id[96];
    Buffer parts; // JSON objects ({"text": …}, {"paste": …}, {"key": "enter"}), each ending with a newline
    bool writing;
} PaneInputQueue;

// how text is sent: keys read in Neovim's notation (keys), and the text pasted and then entered (submit: as Rex's
// rex send --submit, whether or not the program asked for bracketed paste)
typedef struct
{
    bool keys;
    bool submit;
} PaneSendOptions;

static void pane_input_send_to(Pane *pane, const void *data, u64 n);
static void pane_input_send(const void *data, u64 n);
// a key count times, encoded by Rex for the program's keyboard modes (arrows: its cursor keys' mode)
static void pane_input_send_key(Pane *pane, Key key, s32 count);
// text typed into a line editor (a shell's): a line break in it is pasted, so that it doesn't run the line
// A paste with line breaks is text for the pane's program: it asked for bracketed pastes, and isn't a shell known to
// have none, which runs each line (any output can ask).
static bool pane_takes_paste(const Pane *pane);
static void pane_input_type(Pane *pane, const char *text, u64 n);
// text to a pane in any session: 0, or -1 with an error
static s32 pane_input_send_text(const char *session_id, const char *block_id, const char *text, u64 n,
                                PaneSendOptions how);
// rextty ends: what wasn't sent goes
static void pane_input_forget(void);

#endif
