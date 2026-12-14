#pragma once

#include <stdint.h>

constexpr uint32_t ARENA_MAX_TAGS = 64;

struct ArenaTagStats
{
    const char* tag;
    uint64_t bytes;
    uint64_t count;
};

struct Arena
{
    const char* name;
    uint8_t* base;
    uint64_t capacity;
    uint64_t used;
    uint64_t high_water_mark;
    ArenaTagStats tag_stats[ARENA_MAX_TAGS];
    uint32_t tag_count;
};

// Reserves capacity bytes for the arena. Returns false if the memory can't be reserved.
bool arena_init(Arena* arena, uint64_t capacity, const char* name);

// Frees the arena's memory and clears it.
void arena_shutdown(Arena* arena);

// Forgets every allocation, keeping the memory for reuse.
void arena_reset(Arena* arena);

// Returns size zeroed bytes aligned to alignment (a power of two), recording them under tag.
// Returns nullptr and logs an error if the arena is full.
void* arena_alloc(Arena* arena, uint64_t size, uint64_t alignment, const char* tag);

// Returns how many bytes are still free.
uint64_t arena_get_remaining(const Arena& arena);
