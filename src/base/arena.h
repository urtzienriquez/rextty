// Arenas: memory given out in pieces from large blocks and given back all at once. Every lifetime has its own arena
// (a parsed JSON tree, the session's view, the resolved keymap, an open minibuffer…), so nothing in one is freed alone.
// Temporary memory comes from the scratch arenas, in scopes: scratch_begin() … scratch_end().
#ifndef REXTTY_ARENA_H
#define REXTTY_ARENA_H

typedef struct ArenaBlock ArenaBlock;

typedef struct
{
    ArenaBlock *block;      // the newest; each points to the one before
    u64 minimum_block_size; // a new block's size, unless a piece needs more
} Arena;

// a point to come back to: everything pushed after it is given back at once
typedef struct
{
    Arena *arena;
    ArenaBlock *block;
    u64 used;
} ArenaTemp;

#define arena_push_struct(arena, type) ((type *)arena_push((arena), sizeof(type)))
#define arena_push_array(arena, type, count) ((type *)arena_push((arena), sizeof(type) * (u64)(count)))

// append one item to an array that lives in the arena: a full array is copied to one twice as big (the old copy
// stays in the arena until it is cleared, so an array that is never rebuilt wastes at most its own size)
#define arena_array_push(arena, items, count, capacity)                                                                \
    ((items) = arena_array_reserve((arena), (items), sizeof *(items), (count), &(capacity)), &(items)[(count)++])

// a new arena, which lives in its own first block (arena_release frees it too)
static Arena *arena_create(u64 minimum_block_size);
// give back everything, the arena included
static void arena_release(Arena *arena);
// size zeroed bytes, 16-byte aligned
static void *arena_push(Arena *arena, u64 size);
// a NUL-terminated copy of length bytes of text
static char *arena_push_text(Arena *arena, const char *text, u64 length);
// a copy of a string (NULL stays NULL)
static char *arena_copy_text(Arena *arena, const char *text);
static void *arena_array_reserve(Arena *arena, void *items, u64 item_size, s32 count, s32 *capacity);
static ArenaTemp arena_temp_begin(Arena *arena);
static void arena_temp_end(ArenaTemp temp);
// a scope of temporary memory. Pass the arena the caller gives results in (or NULL): the scratch arena is then the
// other one, so ending the scope can't take the results with it.
static ArenaTemp scratch_begin(const Arena *conflict);
#define scratch_end(temp) arena_temp_end(temp)

#endif
