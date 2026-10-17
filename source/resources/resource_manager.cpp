#include "resource_manager.h"

#include "../core/log.h"

#include <stdio.h>
#include <string.h>

static const u32 PAK_MAGIC = 0x4b504250;
static const u32 PAK_VERSION = 1;

static bool Resource_ReadExact(FILE* file, void* data, u64 size)
{
    return fread(data, 1, (size_t)size, file) == size;
}

static bool Resource_CopyPath(char* target, u64 target_size, const char* source)
{
    u64 length = (u64)strlen(source);
    if (length + 1 > target_size)
    {
        return false;
    }

    memcpy(target, source, (size_t)length + 1);
    return true;
}

static bool Resource_LoadPack(Resource_Manager* manager, const char* pack_path)
{
    FILE* file = 0;
    fopen_s(&file, pack_path, "rb");

    if (!file)
    {
        LOG_WARN("Resource pack '%s' not found; loose file mode enabled", pack_path);
        return false;
    }

    u32 magic = 0;
    u32 version = 0;
    u32 entry_count = 0;

    if (!Resource_ReadExact(file, &magic, sizeof(magic)) ||
        !Resource_ReadExact(file, &version, sizeof(version)) ||
        !Resource_ReadExact(file, &entry_count, sizeof(entry_count)))
    {
        fclose(file);
        LOG_ERROR("Resource pack '%s' has an invalid header", pack_path);
        return false;
    }

    if (magic != PAK_MAGIC || version != PAK_VERSION || entry_count > 128)
    {
        fclose(file);
        LOG_ERROR("Resource pack '%s' is not supported", pack_path);
        return false;
    }

    for (u32 index = 0; index < entry_count; ++index)
    {
        u32 type = 0;
        u32 path_length = 0;
        u64 data_size = 0;

        if (!Resource_ReadExact(file, &type, sizeof(type)) ||
            !Resource_ReadExact(file, &path_length, sizeof(path_length)) ||
            !Resource_ReadExact(file, &data_size, sizeof(data_size)))
        {
            fclose(file);
            LOG_ERROR("Resource pack '%s' ended while reading entry metadata", pack_path);
            return false;
        }

        if (path_length == 0 || path_length >= sizeof(manager->entries[index].path))
        {
            fclose(file);
            LOG_ERROR("Resource pack '%s' contains an invalid path", pack_path);
            return false;
        }

        Resource_Entry* entry = manager->entries + index;
        entry->type = (Resource_Type)type;
        entry->data_size = data_size;

        if (!Resource_ReadExact(file, entry->path, path_length))
        {
            fclose(file);
            return false;
        }
        entry->path[path_length] = 0;

        entry->data = (u8*)Arena_Alloc(manager->arena, data_size, 16, "resource_pack_data");
        if (!entry->data || !Resource_ReadExact(file, entry->data, data_size))
        {
            fclose(file);
            return false;
        }
    }

    fclose(file);
    manager->entry_count = entry_count;
    manager->packed_mode = true;
    LOG_INFO("Loaded resource pack '%s' with %u entries", pack_path, entry_count);
    return true;
}

static Resource_Entry* Resource_FindEntry(Resource_Manager* manager, const char* path, Resource_Type type)
{
    for (u32 index = 0; index < manager->entry_count; ++index)
    {
        Resource_Entry* entry = manager->entries + index;
        if (entry->type == type && strcmp(entry->path, path) == 0)
        {
            return entry;
        }
    }

    return 0;
}

static bool Resource_LoadLooseFile(Resource_Manager* manager, const char* path, Resource_Type type, Resource_Entry* entry)
{
    FILE* file = 0;
    fopen_s(&file, path, "rb");

    if (!file)
    {
        LOG_ERROR("Loose resource '%s' was not found", path);
        return false;
    }

    fseek(file, 0, SEEK_END);
    long file_size = ftell(file);
    fseek(file, 0, SEEK_SET);

    if (file_size <= 0)
    {
        fclose(file);
        return false;
    }

    entry->data_size = (u64)file_size;
    entry->data = (u8*)Arena_Alloc(manager->arena, entry->data_size, 16, "resource_loose_data");

    if (!entry->data || !Resource_ReadExact(file, entry->data, entry->data_size))
    {
        fclose(file);
        return false;
    }

    fclose(file);
    entry->type = type;
    return Resource_CopyPath(entry->path, sizeof(entry->path), path);
}

static bool Resource_ReadPpmNumber(const u8* data, u64 data_size, u64* cursor, i32* value)
{
    while (*cursor < data_size)
    {
        u8 c = data[*cursor];
        if (c == '#')
        {
            while (*cursor < data_size && data[*cursor] != '\n')
            {
                *cursor += 1;
            }
        }
        else if (c == ' ' || c == '\n' || c == '\r' || c == '\t')
        {
            *cursor += 1;
        }
        else
        {
            break;
        }
    }

    if (*cursor >= data_size || data[*cursor] < '0' || data[*cursor] > '9')
    {
        return false;
    }

    i32 result = 0;
    while (*cursor < data_size && data[*cursor] >= '0' && data[*cursor] <= '9')
    {
        result = result * 10 + (data[*cursor] - '0');
        *cursor += 1;
    }

    *value = result;
    return true;
}

static bool Resource_DecodePpmToRgba(Arena* arena, const u8* data, u64 data_size, i32* width, i32* height, u8** rgba_pixels)
{
    if (data_size < 2 || data[0] != 'P' || data[1] != '3')
    {
        LOG_ERROR("Only ASCII P3 PPM textures are supported right now");
        return false;
    }

    u64 cursor = 2;
    i32 max_value = 0;

    if (!Resource_ReadPpmNumber(data, data_size, &cursor, width) ||
        !Resource_ReadPpmNumber(data, data_size, &cursor, height) ||
        !Resource_ReadPpmNumber(data, data_size, &cursor, &max_value))
    {
        return false;
    }

    if (*width <= 0 || *height <= 0 || max_value <= 0)
    {
        return false;
    }

    u64 pixel_count = (u64)(*width) * (u64)(*height);
    u8* pixels = ARENA_ALLOC_ARRAY(arena, u8, pixel_count * 4, "texture_rgba");
    if (!pixels)
    {
        return false;
    }

    for (u64 pixel_index = 0; pixel_index < pixel_count; ++pixel_index)
    {
        i32 r = 0;
        i32 g = 0;
        i32 b = 0;

        if (!Resource_ReadPpmNumber(data, data_size, &cursor, &r) ||
            !Resource_ReadPpmNumber(data, data_size, &cursor, &g) ||
            !Resource_ReadPpmNumber(data, data_size, &cursor, &b))
        {
            return false;
        }

        pixels[pixel_index * 4 + 0] = (u8)((r * 255) / max_value);
        pixels[pixel_index * 4 + 1] = (u8)((g * 255) / max_value);
        pixels[pixel_index * 4 + 2] = (u8)((b * 255) / max_value);
        pixels[pixel_index * 4 + 3] = 255;
    }

    *rgba_pixels = pixels;
    return true;
}

bool Resource_Manager_Init(Resource_Manager* manager, Arena* arena, Renderer_Api* renderer_api, Renderer_State* renderer, const char* pack_path)
{
    *manager = {};
    manager->arena = arena;
    manager->renderer_api = renderer_api;
    manager->renderer = renderer;

    Resource_LoadPack(manager, pack_path);
    return true;
}

Renderer_Texture_Handle Resource_LoadTexture(Resource_Manager* manager, const char* path)
{
    for (u32 index = 0; index < manager->texture_count; ++index)
    {
        Resource_Texture* texture = manager->textures + index;
        if (strcmp(texture->path, path) == 0)
        {
            return texture->renderer_texture;
        }
    }

    Resource_Entry loose_entry = {};
    Resource_Entry* entry = Resource_FindEntry(manager, path, RESOURCE_TYPE_TEXTURE);

    if (!entry)
    {
        if (!Resource_LoadLooseFile(manager, path, RESOURCE_TYPE_TEXTURE, &loose_entry))
        {
            return {};
        }

        entry = &loose_entry;
    }

    if (manager->texture_count >= 64)
    {
        LOG_ERROR("Texture resource table is full");
        return {};
    }

    i32 width = 0;
    i32 height = 0;
    u8* rgba_pixels = 0;

    if (!Resource_DecodePpmToRgba(manager->arena, entry->data, entry->data_size, &width, &height, &rgba_pixels))
    {
        LOG_ERROR("Failed to decode texture '%s'", path);
        return {};
    }

    Renderer_Texture_Desc texture_desc = {};
    texture_desc.width = width;
    texture_desc.height = height;
    texture_desc.rgba_pixels = rgba_pixels;

    Renderer_Texture_Handle handle = manager->renderer_api->create_texture(manager->renderer, &texture_desc);
    if (handle.value == 0)
    {
        return {};
    }

    Resource_Texture* texture = manager->textures + manager->texture_count;
    manager->texture_count += 1;
    Resource_CopyPath(texture->path, sizeof(texture->path), path);
    texture->renderer_texture = handle;
    texture->width = width;
    texture->height = height;

    return handle;
}

bool Resource_LoadAudio(Resource_Manager* manager, const char* path, const u8** data, u64* data_size)
{
    Resource_Entry loose_entry = {};
    Resource_Entry* entry = Resource_FindEntry(manager, path, RESOURCE_TYPE_AUDIO);

    if (!entry)
    {
        if (!Resource_LoadLooseFile(manager, path, RESOURCE_TYPE_AUDIO, &loose_entry))
        {
            return false;
        }

        entry = &loose_entry;
    }

    *data = entry->data;
    *data_size = entry->data_size;
    return true;
}
