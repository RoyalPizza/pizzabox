#include "core/file.hpp"
#include "core/log.hpp"
#include "resources/pak_format.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

constexpr int FIRST_RESOURCE_ARGUMENT = 2;
constexpr uint64_t COPY_BUFFER_SIZE = 4096;

static bool pack_write_exact(FILE* file, const void* data, uint64_t size);
static bool pack_write_header(FILE* pack_file, uint32_t entry_count);
static ResourceType pack_get_resource_type(const char* path);
static bool pack_write_file(FILE* pack_file, const char* path);
static bool pack_copy_bytes(FILE* pack_file, FILE* input, uint64_t size);

int main(int argc, char** argv)
{
    if (argc <= FIRST_RESOURCE_ARGUMENT)
    {
        log_error("usage: pack_resources <output.pak> <resource> [resource...]");
        return 1;
    }

    uint32_t entry_count = (uint32_t)(argc - FIRST_RESOURCE_ARGUMENT);
    if (entry_count > PAK_MAX_ENTRIES)
    {
        log_error("Too many resources: %u (the most is %u)", entry_count, PAK_MAX_ENTRIES);
        return 1;
    }

    FILE* pack_file = file_open(argv[1], "wb");
    if (!pack_file)
    {
        log_error("Failed to open output: %s", argv[1]);
        return 1;
    }

    if (!pack_write_header(pack_file, entry_count))
    {
        fclose(pack_file);
        log_error("Failed to write the pack header");
        return 1;
    }

    for (int index = FIRST_RESOURCE_ARGUMENT; index < argc; ++index)
    {
        if (!pack_write_file(pack_file, argv[index]))
        {
            fclose(pack_file);
            return 1;
        }
    }

    if (fclose(pack_file) != 0)
    {
        log_error("Failed to finish writing %s", argv[1]);
        return 1;
    }

    return 0;
}

static bool pack_write_exact(FILE* file, const void* data, uint64_t size)
{
    return fwrite(data, 1, (size_t)size, file) == size;
}

static bool pack_write_header(FILE* pack_file, uint32_t entry_count)
{
    return pack_write_exact(pack_file, &PAK_MAGIC, sizeof(PAK_MAGIC)) &&
           pack_write_exact(pack_file, &PAK_VERSION, sizeof(PAK_VERSION)) &&
           pack_write_exact(pack_file, &entry_count, sizeof(entry_count));
}

static ResourceType pack_get_resource_type(const char* path)
{
    const char* extension = strrchr(path, '.');
    if (extension && strcmp(extension, ".wav") == 0)
    {
        return ResourceType::AUDIO;
    }

    if (extension && strcmp(extension, ".hlsl") == 0)
    {
        return ResourceType::SHADER;
    }

    return ResourceType::TEXTURE;
}

static bool pack_write_file(FILE* pack_file, const char* path)
{
    uint32_t path_length = (uint32_t)strlen(path);
    if (path_length == 0 || path_length >= PAK_MAX_PATH_LENGTH)
    {
        log_error("Resource path is empty or too long: %s", path);
        return false;
    }

    FILE* input = file_open(path, "rb");
    if (!input)
    {
        log_error("Missing resource: %s", path);
        return false;
    }

    long file_size = -1;
    if (fseek(input, 0, SEEK_END) == 0)
    {
        file_size = ftell(input);
    }

    if (file_size <= 0 || fseek(input, 0, SEEK_SET) != 0)
    {
        fclose(input);
        log_error("Resource is empty or unreadable: %s", path);
        return false;
    }

    uint32_t type = (uint32_t)pack_get_resource_type(path);
    uint64_t data_size = (uint64_t)file_size;

    bool written = pack_write_exact(pack_file, &type, sizeof(type)) &&
                   pack_write_exact(pack_file, &path_length, sizeof(path_length)) &&
                   pack_write_exact(pack_file, &data_size, sizeof(data_size)) &&
                   pack_write_exact(pack_file, path, path_length) &&
                   pack_copy_bytes(pack_file, input, data_size);

    fclose(input);

    if (!written)
    {
        log_error("Failed to pack %s", path);
        return false;
    }

    log_output("packed %s (%llu bytes)", path, data_size);
    return true;
}

static bool pack_copy_bytes(FILE* pack_file, FILE* input, uint64_t size)
{
    char buffer[COPY_BUFFER_SIZE];
    uint64_t remaining = size;

    while (remaining > 0)
    {
        uint64_t to_read = remaining;
        if (to_read > COPY_BUFFER_SIZE)
        {
            to_read = COPY_BUFFER_SIZE;
        }

        size_t read_count = fread(buffer, 1, (size_t)to_read, input);
        if (read_count == 0 || !pack_write_exact(pack_file, buffer, read_count))
        {
            return false;
        }

        remaining -= read_count;
    }

    return true;
}
