#include "resources/resource_manager.hpp"

#include "core/file.hpp"
#include "core/log.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

constexpr uint64_t RESOURCE_DATA_ALIGNMENT = 16;
constexpr uint32_t RGBA_BYTES_PER_PIXEL = 4;
constexpr int32_t RGBA_CHANNEL_MAX = 255;
constexpr uint64_t RGBA_PIXEL_ALIGNMENT = 4;

// PPM limits: the format's own (maxval below 65536), Direct3D 11's largest texture, and a cap on
// any number so parsing can't overflow.
constexpr int32_t PPM_MAX_VALUE = 65535;
constexpr int32_t PPM_MAX_SIZE = 16384;
constexpr int32_t PPM_MAX_NUMBER = 1 << 24;
constexpr int32_t DECIMAL_BASE = 10;

static bool resource_read_exact(FILE* file, void* data, uint64_t size);
static bool resource_get_file_size(FILE* file, uint64_t* size);
// Returns the file's size and leaves it at the start. 64-bit: ftell is 32-bit on Windows.
static bool resource_get_file_size(FILE* file, uint64_t* size)
{
    if (_fseeki64(file, 0, SEEK_END) != 0)
    {
        return false;
    }

    int64_t end = _ftelli64(file);
    if (end < 0 || _fseeki64(file, 0, SEEK_SET) != 0)
    {
        return false;
    }

    *size = (uint64_t)end;
    return true;
}

static bool resource_copy_path(char* target, uint64_t target_size, const char* source);
static bool resource_load_pack(ResourceManager* manager, const char* pack_path);
static bool resource_load_pack_entry(ResourceManager* manager,
                                     FILE* file,
                                     uint64_t file_size,
                                     ResourceEntry* entry);
static ResourceEntry* resource_find_entry(ResourceManager* manager,
                                          const char* path,
                                          ResourceType type);
static bool resource_load_loose_file(ResourceManager* manager,
                                     const char* path,
                                     ResourceType type,
                                     ResourceEntry* entry);
static RendererTextureHandle resource_find_texture(const ResourceManager& manager,
                                                   const char* path);
static bool resource_read_ppm_number(const uint8_t* data,
                                     uint64_t data_size,
                                     uint64_t* cursor,
                                     int32_t* value);
static bool resource_decode_ppm_to_rgba(Arena* arena,
                                        const uint8_t* data,
                                        uint64_t data_size,
                                        int32_t* width,
                                        int32_t* height,
                                        uint8_t** rgba_pixels);

void resource_manager_init(ResourceManager* manager,
                           Arena* arena,
                           RendererState* renderer,
                           const char* pack_path)
{
    *manager = {};
    manager->arena = arena;
    manager->renderer = renderer;

    if (!resource_load_pack(manager, pack_path))
    {
        log_warning("Resource pack '%s' not loaded; loading loose files from disk", pack_path);
    }
}

RendererTextureHandle resource_manager_load_texture(ResourceManager* manager, const char* path)
{
    RendererTextureHandle existing = resource_find_texture(*manager, path);
    if (existing.value != 0)
    {
        return existing;
    }

    if (manager->texture_count >= RESOURCE_MAX_TEXTURES)
    {
        log_error("Texture resource table is full; can't load '%s'", path);
        return {};
    }

    // Checked first: a texture that can't be cached would be loaded again on every call.
    ResourceTexture* texture = manager->textures + manager->texture_count;
    if (!resource_copy_path(texture->path, sizeof(texture->path), path))
    {
        log_error("Texture path '%s' is too long (the limit is %u bytes)", path,
                  PAK_MAX_PATH_LENGTH - 1);
        return {};
    }

    // The file's bytes and the decoded pixels are only needed until the GPU has its copy: the
    // arena goes back to here afterwards, whether the load worked or not.
    uint64_t mark = arena_get_mark(*manager->arena);
    ResourceEntry loose_entry = {};
    ResourceEntry* entry = resource_find_entry(manager, path, ResourceType::TEXTURE);

    if (!entry)
    {
        if (!resource_load_loose_file(manager, path, ResourceType::TEXTURE, &loose_entry))
        {
            arena_rewind(manager->arena, mark);
            return {};
        }

        entry = &loose_entry;
    }

    int32_t width = 0;
    int32_t height = 0;
    uint8_t* rgba_pixels = nullptr;

    if (!resource_decode_ppm_to_rgba(manager->arena, entry->data, entry->data_size,
                                     &width, &height, &rgba_pixels))
    {
        log_error("Failed to decode texture '%s'", path);
        arena_rewind(manager->arena, mark);
        return {};
    }

    RendererTextureDescription texture_description = {};
    texture_description.width = width;
    texture_description.height = height;
    texture_description.pixels = rgba_pixels;

    RendererTextureHandle handle = renderer_create_texture(manager->renderer,
                                                           texture_description);
    arena_rewind(manager->arena, mark);
    if (handle.value == 0)
    {
        log_error("Renderer could not create texture '%s'", path);
        return {};
    }

    texture->renderer_texture = handle;
    texture->width = width;
    texture->height = height;
    manager->texture_count += 1;

    return handle;
}

RendererShaderHandle resource_manager_load_shader(ResourceManager* manager, const char* path)
{
    // The renderer copies the bytecode, so a loose file's bytes are dropped afterwards.
    uint64_t mark = arena_get_mark(*manager->arena);
    ResourceEntry loose_entry = {};
    ResourceEntry* entry = resource_find_entry(manager, path, ResourceType::SHADER);

    if (!entry)
    {
        if (!resource_load_loose_file(manager, path, ResourceType::SHADER, &loose_entry))
        {
            arena_rewind(manager->arena, mark);
            return {};
        }

        entry = &loose_entry;
    }

    RendererShaderHandle shader = renderer_create_shader(manager->renderer, path, entry->data,
                                                         entry->data_size);
    arena_rewind(manager->arena, mark);
    return shader;
}

bool resource_manager_load_audio(ResourceManager* manager,
                                 const char* path,
                                 const uint8_t** data,
                                 uint64_t* data_size)
{
    // Audio bytes stay: the sound plays straight from them.
    uint64_t mark = arena_get_mark(*manager->arena);
    ResourceEntry loose_entry = {};
    ResourceEntry* entry = resource_find_entry(manager, path, ResourceType::AUDIO);

    if (!entry)
    {
        if (!resource_load_loose_file(manager, path, ResourceType::AUDIO, &loose_entry))
        {
            arena_rewind(manager->arena, mark);
            return false;
        }

        entry = &loose_entry;
    }

    *data = entry->data;
    *data_size = entry->data_size;
    return true;
}

static bool resource_read_exact(FILE* file, void* data, uint64_t size)
{
    return fread(data, 1, (size_t)size, file) == size;
}

static bool resource_copy_path(char* target, uint64_t target_size, const char* source)
{
    uint64_t length = (uint64_t)strlen(source);
    if (length + 1 > target_size)
    {
        return false;
    }

    memcpy(target, source, (size_t)length + 1);
    return true;
}

static bool resource_load_pack(ResourceManager* manager, const char* pack_path)
{
    FILE* file = file_open(pack_path, "rb");
    if (!file)
    {
        return false;
    }

    uint64_t file_size = 0;
    if (!resource_get_file_size(file, &file_size))
    {
        fclose(file);
        log_error("Resource pack '%s' size could not be read", pack_path);
        return false;
    }

    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t entry_count = 0;

    bool header_read = resource_read_exact(file, &magic, sizeof(magic)) &&
                       resource_read_exact(file, &version, sizeof(version)) &&
                       resource_read_exact(file, &entry_count, sizeof(entry_count));

    if (!header_read)
    {
        fclose(file);
        log_error("Resource pack '%s' has an invalid header", pack_path);
        return false;
    }

    if (magic != PAK_MAGIC || version != PAK_VERSION || entry_count > PAK_MAX_ENTRIES)
    {
        fclose(file);
        log_error("Resource pack '%s' is not supported", pack_path);
        return false;
    }

    // A pack that fails halfway gives its memory back, so loose files can still load.
    uint64_t mark = arena_get_mark(*manager->arena);
    for (uint32_t index = 0; index < entry_count; ++index)
    {
        if (!resource_load_pack_entry(manager, file, file_size, manager->entries + index))
        {
            fclose(file);
            arena_rewind(manager->arena, mark);
            for (uint32_t cleared = 0; cleared <= index; ++cleared)
            {
                manager->entries[cleared] = {};
            }
            log_error("Resource pack '%s' entry %u could not be read", pack_path, index);
            return false;
        }
    }

    fclose(file);
    manager->entry_count = entry_count;
    manager->packed_mode = true;
    log_info("Loaded resource pack '%s' with %u entries", pack_path, entry_count);
    return true;
}

// Reads one entry. Its sizes come from the file, so they are checked against what the file holds
// before anything is allocated.
static bool resource_load_pack_entry(ResourceManager* manager,
                                     FILE* file,
                                     uint64_t file_size,
                                     ResourceEntry* entry)
{
    uint32_t type = 0;
    uint32_t path_length = 0;
    uint64_t data_size = 0;

    bool metadata_read = resource_read_exact(file, &type, sizeof(type)) &&
                         resource_read_exact(file, &path_length, sizeof(path_length)) &&
                         resource_read_exact(file, &data_size, sizeof(data_size));

    if (!metadata_read || path_length == 0 || path_length >= PAK_MAX_PATH_LENGTH)
    {
        return false;
    }

    if (!resource_read_exact(file, entry->path, path_length))
    {
        return false;
    }

    int64_t position = _ftelli64(file);
    if (position < 0 || data_size > file_size - (uint64_t)position)
    {
        return false;
    }

    entry->path[path_length] = 0;
    entry->type = (ResourceType)type;
    entry->data_size = data_size;
    entry->data = (uint8_t*)arena_alloc(manager->arena, data_size, RESOURCE_DATA_ALIGNMENT,
                                        "resource_pack_data");

    if (!entry->data)
    {
        return false;
    }

    return resource_read_exact(file, entry->data, data_size);
}

static ResourceEntry* resource_find_entry(ResourceManager* manager,
                                          const char* path,
                                          ResourceType type)
{
    for (uint32_t index = 0; index < manager->entry_count; ++index)
    {
        ResourceEntry* entry = manager->entries + index;
        if (entry->type == type && strcmp(entry->path, path) == 0)
        {
            return entry;
        }
    }

    return nullptr;
}

static bool resource_load_loose_file(ResourceManager* manager,
                                     const char* path,
                                     ResourceType type,
                                     ResourceEntry* entry)
{
    FILE* file = file_open(path, "rb");
    if (!file)
    {
        log_error("Loose resource '%s' was not found", path);
        return false;
    }

    uint64_t file_size = 0;
    if (!resource_get_file_size(file, &file_size) || file_size == 0)
    {
        fclose(file);
        log_error("Loose resource '%s' is empty or unreadable", path);
        return false;
    }

    entry->data_size = file_size;
    entry->data = (uint8_t*)arena_alloc(manager->arena, entry->data_size, RESOURCE_DATA_ALIGNMENT,
                                        "resource_loose_data");

    if (!entry->data || !resource_read_exact(file, entry->data, entry->data_size))
    {
        fclose(file);
        log_error("Loose resource '%s' could not be read", path);
        return false;
    }

    fclose(file);
    entry->type = type;

    if (!resource_copy_path(entry->path, sizeof(entry->path), path))
    {
        log_error("Loose resource path '%s' is too long", path);
        return false;
    }

    return true;
}

static RendererTextureHandle resource_find_texture(const ResourceManager& manager,
                                                   const char* path)
{
    for (uint32_t index = 0; index < manager.texture_count; ++index)
    {
        const ResourceTexture* texture = manager.textures + index;
        if (strcmp(texture->path, path) == 0)
        {
            return texture->renderer_texture;
        }
    }

    return {};
}

static bool resource_read_ppm_number(const uint8_t* data,
                                     uint64_t data_size,
                                     uint64_t* cursor,
                                     int32_t* value)
{
    while (*cursor < data_size)
    {
        uint8_t character = data[*cursor];
        if (character == '#')
        {
            while (*cursor < data_size && data[*cursor] != '\n')
            {
                *cursor += 1;
            }
        }
        else if (character == ' ' || character == '\n' || character == '\r' || character == '\t')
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

    int32_t result = 0;
    while (*cursor < data_size && data[*cursor] >= '0' && data[*cursor] <= '9')
    {
        result = result * DECIMAL_BASE + (data[*cursor] - '0');
        *cursor += 1;
        if (result > PPM_MAX_NUMBER)
        {
            return false;
        }
    }

    *value = result;
    return true;
}

static bool resource_decode_ppm_to_rgba(Arena* arena,
                                        const uint8_t* data,
                                        uint64_t data_size,
                                        int32_t* width,
                                        int32_t* height,
                                        uint8_t** rgba_pixels)
{
    if (data_size < 2 || data[0] != 'P' || data[1] != '3')
    {
        log_error("Only ASCII P3 PPM textures are supported right now");
        return false;
    }

    uint64_t cursor = 2;
    int32_t max_value = 0;

    bool header_read = resource_read_ppm_number(data, data_size, &cursor, width) &&
                       resource_read_ppm_number(data, data_size, &cursor, height) &&
                       resource_read_ppm_number(data, data_size, &cursor, &max_value);

    if (!header_read || *width <= 0 || *height <= 0 || max_value <= 0)
    {
        return false;
    }

    if (*width > PPM_MAX_SIZE || *height > PPM_MAX_SIZE || max_value > PPM_MAX_VALUE)
    {
        log_error("PPM is %dx%d with maxval %d; the limits are %dx%d and %d", *width, *height,
                  max_value, PPM_MAX_SIZE, PPM_MAX_SIZE, PPM_MAX_VALUE);
        return false;
    }

    uint64_t pixel_count = (uint64_t)(*width) * (uint64_t)(*height);
    uint64_t pixel_bytes = pixel_count * RGBA_BYTES_PER_PIXEL;
    uint8_t* pixels = (uint8_t*)arena_alloc(arena, pixel_bytes, RGBA_PIXEL_ALIGNMENT,
                                            "texture_rgba");
    if (!pixels)
    {
        return false;
    }

    for (uint64_t pixel_index = 0; pixel_index < pixel_count; ++pixel_index)
    {
        int32_t red = 0;
        int32_t green = 0;
        int32_t blue = 0;

        bool pixel_read = resource_read_ppm_number(data, data_size, &cursor, &red) &&
                          resource_read_ppm_number(data, data_size, &cursor, &green) &&
                          resource_read_ppm_number(data, data_size, &cursor, &blue);

        if (!pixel_read || red > max_value || green > max_value || blue > max_value)
        {
            return false;
        }

        uint8_t* pixel = pixels + pixel_index * RGBA_BYTES_PER_PIXEL;
        pixel[0] = (uint8_t)((red * RGBA_CHANNEL_MAX) / max_value);
        pixel[1] = (uint8_t)((green * RGBA_CHANNEL_MAX) / max_value);
        pixel[2] = (uint8_t)((blue * RGBA_CHANNEL_MAX) / max_value);
        pixel[3] = (uint8_t)RGBA_CHANNEL_MAX;
    }

    *rgba_pixels = pixels;
    return true;
}
