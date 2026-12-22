// What the rest of rextty uses from lua_api.c (the file says what it does).
#ifndef REXTTY_COMMANDS_LUA_API_H
#define REXTTY_COMMANDS_LUA_API_H

// a command a Lua config defined: name -> function
typedef struct
{
    char *name;
    s32 lua_ref;
    char *desc;
} UserCommand;

static void lua_api_free_user_commands(void);
static s32 lua_api_print(lua_State *l);
static s32 lua_api_theme_get(const char *name, Theme *theme);
static void lua_api_theme_names(Arena *arena, char ***names, s32 *count, s32 *capacity);
static void lua_api_open(void);

#endif
