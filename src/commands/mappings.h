// What the rest of rextty uses from mappings.c (the file says what it does).
#ifndef REXTTY_COMMANDS_MAPPINGS_H
#define REXTTY_COMMANDS_MAPPINGS_H

// what keys do by the user's own word: rextty.keymap.set, :map and its family, a bufferplugin
typedef struct
{
    const char *mode;          // "normal", "visual", "operator", "terminal", a Rex mode's name; NULL: every mode
    char buffer_id[96];        // only while this buffer is focused; "": in every one
    const char *lhs;           // as it was given
    Key keys[KEYMAP_MAX_KEYS]; // the same, normalized (key_spelling_normalize)
    s32 key_count;
    const char *rhs; // the keys it types (NULL: a function runs)
    s32 lua_ref;     // the function
    bool expr;       // the function returns the keys to type
    bool remap;      // the keys it types can be mapped too
    bool nowait;     // it runs though a longer mapping starts with its keys
    const char *desc;
} Mapping;

typedef struct
{
    const char *buffer_id, *rhs, *desc; // (buffer_id NULL: every buffer)
    s32 lua_ref;
    bool expr, remap, nowait, unique;
} MappingOptions;

// a keymap mode as the user names it (Neovim's letter or a word) -> as Mapping.mode has it; NULL: every mode
static const char *mapping_mode_of(const char *mode);
// 0, or -1 and fail (the function is the caller's still)
static s32 mapping_set(const char *mode, const char *lhs, const MappingOptions *how);
// false: there was none (buffer_id "": every buffer's)
static bool mapping_del(const char *mode, const char *lhs, const char *buffer_id);
// a mapping away, or if there is none a default or a binding of Rex's; -1 and fail
static s32 mapping_unset(const char *mode, const char *lhs);
static void mapping_clear_buffer(const char *buffer_id);
static void mapping_clear(void);
static void mapping_forget_functions(void);
static s32 mapping_count(void);
static const Mapping *mapping_at(s32 i);
// the mapping of these keys in this mode exactly, else NULL; *longer: set to true if one goes on after them
static const Mapping *mapping_find(const char *mode, const char *buffer_id, const Key *keys, s32 count, bool *longer);
static void mapping_run(const Mapping *mapping);
// the count typed before the mapping that runs (rextty.v.count); 0: none
static s32 mapping_typed_count(void);
// what it does, without its description
static const char *mapping_runs(const Mapping *mapping);
// the command line it runs, if it is one and nothing more (":split<CR>", "<Cmd>split<CR>")
static bool mapping_command_line(const Mapping *mapping, Buffer *out);
static s32 command_keys(Args *a);
static s32 command_map(Args *a);
static s32 command_unmap(Args *a);

#endif
