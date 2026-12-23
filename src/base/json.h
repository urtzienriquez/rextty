// A small JSON parser (a tree of nodes) and helpers to write JSON.
#ifndef REXTTY_JSON_H
#define REXTTY_JSON_H

typedef enum
{
    J_NULL,
    J_BOOL,
    J_NUM,
    J_STR,
    J_ARR,
    J_OBJ
} JsonType;

typedef struct Json
{
    JsonType type;
    char *key; // as a member of an object (else NULL)
    char *s;   // J_STR: NUL-terminated (may contain NULs: slen)
    u64 slen;
    f64 n;              // J_NUM
    bool b;             // J_BOOL
    struct Json *child; // J_ARR, J_OBJ: first element
    struct Json *next;  // next sibling
    Arena *arena;       // the tree's: every node and string of a tree is in it
} Json;

// A tree in an arena of its own. NULL on malformed input (or nesting deeper than 128, or millions of values).
static Json *json_parse(const char *text, u64 len);
// give back the whole tree j is in (any of its nodes will do)
static void json_free(Json *j);
// a copy of j and what it holds, as a tree of its own
static Json *json_clone(const Json *j);
// NULL if missing
static const Json *json_get(const Json *obj, const char *key);
// the first of that member's children (NULL: none, or no such member), for a loop over them
static const Json *json_first(const Json *obj, const char *key);
static const char *json_get_str(const Json *obj, const char *key, const char *def);
static f64 json_get_num(const Json *obj, const char *key, f64 def);
static s64 json_get_int(const Json *obj, const char *key, s64 def, s64 min, s64 max);
static bool json_get_bool(const Json *obj, const char *key, bool def);
static s32 json_len(const Json *arr);
// Writing: a quoted, escaped string.
static bool json_is_number(const char *s);
static void json_quote(Buffer *b, const char *s, u64 len);
static void json_quote_str(Buffer *b, const char *s);
// a value back to JSON text
static void json_write_number(Buffer *b, f64 number);
static void json_write(Buffer *b, const Json *j);
static void json_kv(Buffer *b, const char *key, const char *val);

#endif
