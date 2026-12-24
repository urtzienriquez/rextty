// What the rest of rextty uses from autocmds.c (the file says what it does).
#ifndef REXTTY_COMMANDS_AUTOCMDS_H
#define REXTTY_COMMANDS_AUTOCMDS_H

// What an event is about, in the table its autocmds get (Neovim's args): the fields set ("" and has_exit_code
// false: not in it). session is the one on screen when not set.
typedef struct
{
    char session[96];
    char tab[96];
    char pane[96]; // a buffer's id
    char buffertype[64];
    char theme[128];
    char mode[16];
    char client[96]; // another client's id
    char agent[48];  // the agent of agent_changed, and what it does
    char status[16];
    s32 exit_code;
    bool has_exit_code;
    // What a pattern is compared with: the name of what the event is about, and a buffer's program. "": looked up when
    // the event happens (autocmd_name), so set only for what rextty can't look up then
    char name[160];
    char program[64];
    s32 data_ref; // rextty.autocmd.run's data, a reference into the Lua state (0: none)
} AutocmdArgs;

// An event's place in the table of them, -1: none of that name
static s32 autocmd_event_index(const char *name);
static bool autocmd_event_has_buffer(s32 event);
// ref: a reference to the Lua table of its function, patterns and desc, which is the autocmd's from here on
static void autocmd_add(s32 id, s32 event, s32 ref, const char *group, const char *buffer_id, bool once);
static s32 autocmd_new_id(void);
// removes that at a place of autocmds.items, whose places stay until autocmd_tidy
static void autocmd_remove(s32 i);
static void autocmd_tidy(void);
// the Lua state is a new one: none
static void autocmd_forget_all(void);
// run the event's autocmds (of one group: group, else NULL), given what it's about (NULL: nothing more)
static void autocmd_emit_group(const char *event, const AutocmdArgs *args, const char *group);
static void autocmd_emit_with(const char *event, const AutocmdArgs *args);
static void autocmd_emit(const char *event);
// the same before something closes: -1, with the error, when one failed, which stops the closing; force: it goes on
static s32 autocmd_emit_closing(const char *event, const AutocmdArgs *args, bool force);
// the same, once the work in hand is done (from app_tick): for what happens where Lua can't run, as a pane's output
// is read
static void autocmd_emit_later(const char *event, const AutocmdArgs *args);
static void autocmd_emit_queued(void);

#endif
