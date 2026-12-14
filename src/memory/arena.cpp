#include "memory/arena.hpp"

#include "core/log.hpp"

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint64_t arena_align_forward(uint64_t value, uint64_t alignment);
static void arena_record_tag(Arena* arena, const char* tag, uint64_t bytes);

bool arena_init(Arena* arena, uint64_t capacity, const char* name)
{
    *arena = {};
    arena->name = name;
    arena->capacity = capacity;
    arena->base = (uint8_t*)malloc((size_t)capacity);

    if (!arena->base)
    {
        log_error("Arena '%s' failed to reserve %llu bytes", name, capacity);
        return false;
    }

    log_info("Arena '%s' initialized with %llu bytes", name, capacity);
    return true;
}

void arena_shutdown(Arena* arena)
{
    if (arena->base)
    {
        free(arena->base);
    }

    *arena = {};
}

void arena_reset(Arena* arena)
{
    arena->used = 0;
    arena->tag_count = 0;
}

void* arena_alloc(Arena* arena, uint64_t size, uint64_t alignment, const char* tag)
{
    if (!tag)
    {
        tag = "untagged";
    }

    // Align the address, not the offset: the block itself is only as aligned as malloc made it.
    assert(alignment != 0 && (alignment & (alignment - 1)) == 0);
    uint64_t base_address = (uint64_t)(uintptr_t)arena->base;
    uint64_t aligned_address = arena_align_forward(base_address + arena->used, alignment);
    uint64_t aligned_used = aligned_address - base_address;
    uint64_t next_used = aligned_used + size;

    if (next_used > arena->capacity)
    {
        log_error("Arena '%s' overflow: requested %llu bytes for tag '%s', remaining %llu bytes",
                  arena->name, size, tag, arena_get_remaining(*arena));
        return nullptr;
    }

    void* result = arena->base + aligned_used;
    memset(result, 0, (size_t)size);

    arena->used = next_used;
    if (arena->used > arena->high_water_mark)
    {
        arena->high_water_mark = arena->used;
    }

    arena_record_tag(arena, tag, size);
    return result;
}

uint64_t arena_get_remaining(const Arena& arena)
{
    return arena.capacity - arena.used;
}

// alignment must be a power of two.
static uint64_t arena_align_forward(uint64_t value, uint64_t alignment)
{
    uint64_t mask = alignment - 1;
    return (value + mask) & ~mask;
}

static void arena_record_tag(Arena* arena, const char* tag, uint64_t bytes)
{
    for (uint32_t index = 0; index < arena->tag_count; ++index)
    {
        ArenaTagStats* stats = arena->tag_stats + index;
        if (strcmp(stats->tag, tag) == 0)
        {
            stats->bytes += bytes;
            stats->count += 1;
            return;
        }
    }

    if (arena->tag_count >= ARENA_MAX_TAGS)
    {
        return;
    }

    ArenaTagStats* stats = arena->tag_stats + arena->tag_count;
    stats->tag = tag;
    stats->bytes = bytes;
    stats->count = 1;
    arena->tag_count += 1;
}
