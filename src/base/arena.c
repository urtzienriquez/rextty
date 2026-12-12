// Arenas (arena.h). A block is a header and its bytes; pieces are 16-byte aligned. The arena itself is the first
// piece of its oldest block.

struct ArenaBlock
{
    ArenaBlock *previous;
    u64 size; // bytes after the header
    u64 used;
};

enum
{
    ARENA_ALIGNMENT = 16,
    ARENA_HEADER_SIZE = (sizeof(ArenaBlock) + ARENA_ALIGNMENT - 1) & ~(u64)(ARENA_ALIGNMENT - 1),
    ARENA_SELF_SIZE = (sizeof(Arena) + ARENA_ALIGNMENT - 1) & ~(u64)(ARENA_ALIGNMENT - 1),
    SCRATCH_BLOCK_SIZE = 1 << 20,
};

static Arena *scratch_arenas[2];

static ArenaBlock *arena_new_block(u64 size, ArenaBlock *previous)
{
    ArenaBlock *block = xmalloc(ARENA_HEADER_SIZE + size);
    block->previous = previous;
    block->size = size;
    block->used = 0;
    return block;
}

// free the blocks newer than keep (never NULL: the oldest block holds the arena)
static void arena_free_blocks_after(Arena *arena, ArenaBlock *keep)
{
    ArenaBlock *block = arena->block;
    while (block != keep)
    {
        ArenaBlock *previous = block->previous;
        free(block);
        block = previous;
    }
    arena->block = keep;
}

static void *arena_push(Arena *arena, u64 size)
{
    size = (size + ARENA_ALIGNMENT - 1) & ~(u64)(ARENA_ALIGNMENT - 1);
    ArenaBlock *block = arena->block;
    if (block->size - block->used < size)
    {
        block = arena->block = arena_new_block(MAX(size, arena->minimum_block_size), block);
    }
    u8 *piece = (u8 *)block + ARENA_HEADER_SIZE + block->used;
    block->used += size;
    memset(piece, 0, size);
    return piece;
}

static Arena *arena_create(u64 minimum_block_size)
{
    minimum_block_size = MAX(minimum_block_size, 4 * sizeof(Arena));
    Arena bootstrap = {arena_new_block(minimum_block_size, NULL), minimum_block_size};
    Arena *arena = arena_push_struct(&bootstrap, Arena);
    *arena = bootstrap;
    return arena;
}

static void arena_release(Arena *arena)
{
    // The arena itself is in the oldest block, freed last: nothing may touch it after that
    // (arena_free_blocks_after writes arena->block, so it can't be used here).
    ArenaBlock *block = arena ? arena->block : NULL;
    while (block)
    {
        ArenaBlock *previous = block->previous;
        free(block);
        block = previous;
    }
}

static char *arena_push_text(Arena *arena, const char *text, u64 length)
{
    char *copy = arena_push(arena, length + 1);
    if (length)
    {
        memcpy(copy, text, length);
    }
    return copy;
}

static char *arena_copy_text(Arena *arena, const char *text)
{
    return text ? arena_push_text(arena, text, strlen(text)) : NULL;
}

static void *arena_array_reserve(Arena *arena, void *items, u64 item_size, s32 count, s32 *capacity)
{
    if (count < *capacity)
    {
        return items;
    }
    *capacity = *capacity ? *capacity * 2 : 8;
    void *grown = arena_push(arena, item_size * (u64)*capacity);
    if (count)
    {
        memcpy(grown, items, item_size * (u64)count);
    }
    return grown;
}

static ArenaTemp arena_temp_begin(Arena *arena)
{
    return (ArenaTemp){arena, arena->block, arena->block->used};
}

static void arena_temp_end(ArenaTemp temp)
{
    arena_free_blocks_after(temp.arena, temp.block);
    temp.block->used = temp.used;
}

static ArenaTemp scratch_begin(const Arena *conflict)
{
    for (s32 i = 0; i < 2; i++)
    {
        if (!scratch_arenas[i])
        {
            scratch_arenas[i] = arena_create(SCRATCH_BLOCK_SIZE);
        }
    }
    return arena_temp_begin(scratch_arenas[0] == conflict ? scratch_arenas[1] : scratch_arenas[0]);
}
