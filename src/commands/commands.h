// What the rest of rextty uses from commands.c (the file says what it does).
#ifndef REXTTY_COMMANDS_COMMANDS_H
#define REXTTY_COMMANDS_COMMANDS_H

// a parsed command line
#define MAX_ARGS 32
typedef struct
{
    s32 argc;
    char *argv[MAX_ARGS];
    bool bang;        // the name ended with '!'
    const char *rest; // the text after the name (for commands that take a line)
    // Neovim's count before the name (:3tabnext, :$tabmove; a key's: 3gt), for a command whose row says it takes one
    bool has_count;
    s32 count; // (COMMAND_COUNT_LAST: $)
} Args;
#define COMMAND_COUNT_LAST INT32_MAX
typedef s32 (*CmdFn)(Args *a);

static const char *command_arg(Args *a, s32 i);
static const char *command_text_after(Args *a, s32 words);
// the word at i, else the count typed before the name as a word ("3", "$"), else NULL
static const char *command_arg_or_count(Args *a, s32 i, char *buffer, u64 size);
static s32 command_detach(Args *a);
static s32 command_sessionclose(Args *a);
static s32 command_serverstop(Args *a);
static s32 command_sessionnew(Args *a);
static s32 command_session(Args *a);
static s32 command_sessions(Args *a);
static s32 command_sessionnext(Args *a);
static s32 command_sessionprevious(Args *a);
static s32 command_sessionrename(Args *a);
// the index of the tab shown (-1: none)
static s32 tab_index_of(const char *id);
static s32 tab_current_index(void);
static s32 command_tabnew(Args *a);
static void tab_focus_id(const char *id);
static s32 command_tabnext(Args *a);
static s32 command_tabprevious(Args *a);
static s32 command_tabfirst(Args *a);
static s32 command_tablast(Args *a);
static s32 command_tabrename(Args *a);
static s32 command_tabclose(Args *a);
static s32 command_tabonly(Args *a);
static s32 command_split(Args *a);
static s32 command_vsplit(Args *a);
static s32 command_new(Args *a);
static s32 command_vnew(Args *a);
static s32 command_terminal(Args *a);
static s32 command_windowfocus(Args *a);
static s32 command_windownavigate(Args *a);
// the direction the first argument names: 0 left, 1 down, 2 up, 3 right; -1 (and fail) if none
static s32 command_direction_arg(Args *a);
static s32 command_resize(Args *a);
static s32 command_vertical(Args *a);
static s32 command_tab(Args *a);
static s32 command_windowzoom(Args *a);
static s32 command_close(Args *a);
// end a pane, or a tab with its panes, held for :undo
static void command_close_block(const char *id);
// the session with its programs, held for :undo (force: an autocmd can't stop it)
static void session_close_now(const char *id, bool force);
static s32 session_close(const char *id, bool force);
static s32 tab_close(const char *tab_id, bool force);
static void command_close_tab(const char *id);
// a word for where a split goes, as Rex's direction and side; -1: none (no error recorded)
static s32 command_split_side(const char *word, const char **direction, const char **side);
static s32 command_only(Args *a);
// TEXT: typed into the pane; nothing: the next key is sent to it as it is
static s32 command_buffersend(Args *a);
static s32 command_font(Args *a);
static s32 command_redraw(Args *a);
static s32 command_reload(Args *a);

#endif
