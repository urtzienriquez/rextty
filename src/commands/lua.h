// What the rest of rextty uses from lua.c (the file says what it does).
#ifndef REXTTY_COMMANDS_LUA_H
#define REXTTY_COMMANDS_LUA_H

// the Lua state (NULL before it starts)
static lua_State *config_state(void);
// 0: idle, 1: running Lua, 2: running init.lua
static s32 config_busy(void);
static s32 config_pcall(s32 nargs, s32 nresults);
static void config_unref(s32 ref);
// call a stored function; 0 or -1 (notified)
static s32 config_call_ref(s32 ref, const char *arg);
static void config_push_tab(s32 i);
// its string result (malloc'd), or NULL
static char *config_call_string(Arena *arena, s32 ref, const char *window_id);
static s32 config_user_command(s32 ref, s32 argc, char **argv, bool bang);
// What an event is about, in the table its autocmds get (Neovim's args): the fields set ("" and has_exit_code
// false: not in it). session is the one on screen when not set.
typedef struct
{
    char session[96];
    char tab[96];
    char pane[96]; // a pane's id
    char panetype[64];
    char theme[128];
    char mode[16];
    char client[96]; // another client's id
    s32 exit_code;
    bool has_exit_code;
} AutocmdArgs;

// run the event's autocmds, given its name and what it's about (NULL: nothing more)
static void config_emit_with(const char *event, const AutocmdArgs *args);
static void config_emit(const char *event);
// the same, once the work in hand is done (from app_tick): for what happens where Lua can't run, as a pane's output
// is read
static void config_emit_later(const char *event, const AutocmdArgs *args);
static void config_emit_queued(void);
static s32 config_run(const char *code);
// a new state, and run init.lua
static void config_setup(void);
static void config_teardown(void);

#endif
