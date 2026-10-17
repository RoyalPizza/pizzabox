#include "arena.h"

#include "../core/log.h"

#include <stdlib.h>
#include <string.h>

static u64 Arena_AlignForward(u64 value, u64 alignment)
{
    u64 result = value;

    if (alignment > 0)
    {
        u64 mask = alignment - 1;
        result = (value + mask) & ~mask;
    }

    return result;
}

static void Arena_RecordTag(Arena* arena, const char* tag, u64 bytes)
{
    if (!tag)
    {
        tag = "untagged";
    }

    for (u32 index = 0; index < arena->tag_count; ++index)
    {
        Arena_Tag_Stats* stats = arena->tag_stats + index;
        if (strcmp(stats->tag, tag) == 0)
        {
            stats->bytes += bytes;
            stats->count += 1;
            return;
        }
    }

    if (arena->tag_count < 64)
    {
        Arena_Tag_Stats* stats = arena->tag_stats + arena->tag_count;
        stats->tag = tag;
        stats->bytes = bytes;
        stats->count = 1;
        arena->tag_count += 1;
    }
}

bool Arena_Init(Arena* arena, u64 capacity, const char* name)
{
    *arena = {};
    arena->name = name;
    arena->capacity = capacity;
    arena->base = (u8*)malloc((size_t)capacity);

    if (!arena->base)
    {
        LOG_ERROR("Arena '%s' failed to reserve %llu bytes", name, capacity);
        return false;
    }

    LOG_INFO("Arena '%s' initialized with %llu bytes", name, capacity);
    return true;
}

void Arena_Shutdown(Arena* arena)
{
    if (arena->base)
    {
        free(arena->base);
    }

    *arena = {};
}

void Arena_Reset(Arena* arena)
{
    arena->used = 0;
    arena->tag_count = 0;
}

void* Arena_Alloc(Arena* arena, u64 size, u64 alignment, const char* tag)
{
    u64 aligned_used = Arena_AlignForward(arena->used, alignment);
    u64 next_used = aligned_used + size;

    if (next_used > arena->capacity)
    {
        LOG_ERROR(
            "Arena '%s' overflow: requested %llu bytes for tag '%s', remaining %llu bytes",
            arena->name,
            size,
            tag ? tag : "untagged",
            Arena_GetRemaining(arena));
        return 0;
    }

    void* result = arena->base + aligned_used;
    memset(result, 0, (size_t)size);

    arena->used = next_used;
    if (arena->used > arena->high_water_mark)
    {
        arena->high_water_mark = arena->used;
    }

    Arena_RecordTag(arena, tag, size);
    return result;
}

u64 Arena_GetRemaining(Arena* arena)
{
    return arena->capacity - arena->used;
}
