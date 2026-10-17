#ifndef PIZZABOX_ARENA_H
#define PIZZABOX_ARENA_H

#include "../core/common.h"

#include <stddef.h>

struct Arena_Tag_Stats
{
    const char* tag;
    u64 bytes;
    u64 count;
};

struct Arena
{
    const char* name;
    u8* base;
    u64 capacity;
    u64 used;
    u64 high_water_mark;
    Arena_Tag_Stats tag_stats[64];
    u32 tag_count;
};

bool Arena_Init(Arena* arena, u64 capacity, const char* name);
void Arena_Shutdown(Arena* arena);
void Arena_Reset(Arena* arena);
void* Arena_Alloc(Arena* arena, u64 size, u64 alignment, const char* tag);
u64 Arena_GetRemaining(Arena* arena);

#define ARENA_ALLOC_STRUCT(arena, type, tag) (type*)Arena_Alloc((arena), sizeof(type), alignof(type), (tag))
#define ARENA_ALLOC_ARRAY(arena, type, count, tag) (type*)Arena_Alloc((arena), sizeof(type) * (u64)(count), alignof(type), (tag))

#endif
