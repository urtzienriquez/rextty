// What the rest of rextty uses from lua.c (the file says what it does).
#ifndef REXTTY_COMMANDS_LUA_H
#define REXTTY_COMMANDS_LUA_H

// the Lua state (NULL before it starts)
static lua_State *config_state(void);
// 0: idle, 1: running Lua, 2: running init.lua
static s32 config_busy(void);
static s32 config_pcall(s32 nargs, s32 nresults);
// call the function under its nargs arguments (popped): 0 with its nresults, or -1 with an error (config_pcall:
// notified too)
static s32 config_try(s32 nargs, s32 nresults);
static s32 config_pcall(s32 nargs, s32 nresults);
static void config_unref(s32 ref);
// call a stored function; 0 or -1 (notified)
static s32 config_call_ref(s32 ref);
// its string result (malloc'd), or NULL
static char *config_call_string(Arena *arena, s32 ref, const char *window_id);
static s32 config_user_command(s32 ref, s32 argc, char **argv, bool bang);
static s32 config_run(const char *code);
// a new state, and run init.lua
static void config_setup(void);
static void config_teardown(void);

#endif
