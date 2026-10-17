#ifndef PIZZABOX_RESOURCE_MANAGER_H
#define PIZZABOX_RESOURCE_MANAGER_H

#include "../core/common.h"
#include "../memory/arena.h"
#include "../renderer/renderer.h"

enum Resource_Type
{
    RESOURCE_TYPE_TEXTURE = 1,
    RESOURCE_TYPE_AUDIO = 2,
};

struct Resource_Entry
{
    Resource_Type type;
    char path[128];
    u64 data_size;
    u8* data;
};

struct Resource_Texture
{
    char path[128];
    Renderer_Texture_Handle renderer_texture;
    i32 width;
    i32 height;
};

struct Resource_Manager
{
    Arena* arena;
    Renderer_Api* renderer_api;
    Renderer_State* renderer;
    bool packed_mode;
    Resource_Entry entries[128];
    u32 entry_count;
    Resource_Texture textures[64];
    u32 texture_count;
};

bool Resource_Manager_Init(Resource_Manager* manager, Arena* arena, Renderer_Api* renderer_api, Renderer_State* renderer, const char* pack_path);
Renderer_Texture_Handle Resource_LoadTexture(Resource_Manager* manager, const char* path);
bool Resource_LoadAudio(Resource_Manager* manager, const char* path, const u8** data, u64* data_size);

#endif
