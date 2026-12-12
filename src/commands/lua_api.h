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

static s32 lua_api_cmd(lua_State *l);
static s32 lua_api_keymap_group(lua_State *l);
static s32 lua_api_keymap_set(lua_State *l);
static s32 lua_api_keymap_del(lua_State *l);
static s32 lua_api_keymap_list(lua_State *l);
static s32 lua_api_action_run(lua_State *l);
static s32 lua_api_action_list(lua_State *l);
static s32 lua_api_command_set(lua_State *l);
static s32 lua_api_command_del(lua_State *l);
static s32 lua_api_command_list(lua_State *l);
static void lua_api_free_user_commands(void);
static s32 lua_api_session_list(lua_State *l);
static s32 lua_api_session_current(lua_State *l);
static s32 lua_api_server_list(lua_State *l);
static s32 lua_api_server_current(lua_State *l);
static s32 lua_api_tab_list(lua_State *l);
static s32 lua_api_pane_current(lua_State *l);
static s32 lua_api_pane_list(lua_State *l);
static s32 lua_api_pane_send(lua_State *l);
static s32 lua_api_notify(lua_State *l);
static s32 lua_api_print(lua_State *l);
static s32 lua_api_autocmd_set(lua_State *l);
static s32 lua_api_autocmd_del(lua_State *l);
static s32 lua_api_autocmd_list(lua_State *l);
static s32 lua_api_theme_get(const char *name, Theme *theme);
static void lua_api_theme_names(Arena *arena, char ***names, s32 *count, s32 *capacity);
static s32 lua_api_theme_set(lua_State *l);
static s32 lua_api_theme_del(lua_State *l);
static s32 lua_api_theme_list(lua_State *l);
static s32 lua_api_theme_get_table(lua_State *l);
static s32 lua_api_color_set(lua_State *l);
static s32 lua_api_color_get(lua_State *l);
static s32 lua_api_color_list(lua_State *l);
static s32 lua_api_ui_select(lua_State *l);
static s32 lua_api_ui_input(lua_State *l);
static void lua_api_open(void);

#endif
