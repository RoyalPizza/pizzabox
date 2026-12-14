#pragma once

#include "memory/arena.hpp"
#include "renderer/renderer.hpp"
#include "resources/pak_format.hpp"

#include <stdint.h>

constexpr uint32_t RESOURCE_MAX_TEXTURES = 64;

struct ResourceEntry
{
    ResourceType type;
    char path[PAK_MAX_PATH_LENGTH];
    uint64_t data_size;
    uint8_t* data;
};

struct ResourceTexture
{
    char path[PAK_MAX_PATH_LENGTH];
    RendererTextureHandle renderer_texture;
    int32_t width;
    int32_t height;
};

struct ResourceManager
{
    Arena* arena;
    RendererState* renderer;
    bool packed_mode;
    ResourceEntry entries[PAK_MAX_ENTRIES];
    uint32_t entry_count;
    ResourceTexture textures[RESOURCE_MAX_TEXTURES];
    uint32_t texture_count;
};

// Sets up the manager and loads pack_path if it exists. Without a pack, resources are
// loaded as loose files from disk. File data lives in arena.
void resource_manager_init(ResourceManager* manager,
                           Arena* arena,
                           RendererState* renderer,
                           const char* pack_path);

// Loads a PPM texture from the pack or disk, or returns the one already loaded. The file's bytes
// are not kept (the GPU has the texture). The manager owns the texture: don't destroy it, or a
// later load of the same path returns the dead handle. Returns a handle with value 0 and logs an
// error on failure (missing or broken file, path longer than PAK_MAX_PATH_LENGTH - 1, table
// full).
RendererTextureHandle resource_manager_load_texture(ResourceManager* manager, const char* path);

// Finds a compiled shader (.cso) in the pack or loads it from disk and creates it; each call
// creates a new shader. The file's bytes are not kept. Returns handle 0 and logs an error on
// failure.
RendererShaderHandle resource_manager_load_shader(ResourceManager* manager, const char* path);

// Finds a WAV file's bytes in the pack or loads them from disk. A loose file's bytes stay in the
// arena (sounds play from them); each call loads it again, so load each sound once.
// Returns false and logs an error on failure.
bool resource_manager_load_audio(ResourceManager* manager,
                                 const char* path,
                                 const uint8_t** data,
                                 uint64_t* data_size);
