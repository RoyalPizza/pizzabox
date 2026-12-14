#include "core/file.hpp"
#include "core/log.hpp"
#include "resources/pak_format.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

constexpr int FIRST_RESOURCE_ARGUMENT = 2;
constexpr uint64_t COPY_BUFFER_SIZE = 4096;
constexpr uint32_t PACK_MAX_OUTPUT_PATH = 1024;

static bool pack_write_exact(FILE* file, const void* data, uint64_t size);
static bool pack_write_header(FILE* pack_file, uint32_t entry_count);
static ResourceType pack_get_resource_type(const char* path);
static bool pack_write_file(FILE* pack_file, const char* path);
static bool pack_copy_bytes(FILE* pack_file, FILE* input, uint64_t size);
static bool pack_write_all(const char* output_path, int argc, char** argv);
static bool pack_extension_is(const char* extension, const char* lowercase);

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

    // Written beside the pack first, then moved over it: a failed run leaves the old pack whole.
    char temporary_path[PACK_MAX_OUTPUT_PATH];
    int written = snprintf(temporary_path, sizeof(temporary_path), "%s.tmp", argv[1]);
    if (written <= 0 || written >= (int)sizeof(temporary_path))
    {
        log_error("Output path is too long: %s", argv[1]);
        return 1;
    }

    if (!pack_write_all(temporary_path, argc, argv))
    {
        file_remove(temporary_path);
        return 1;
    }

    if (!file_replace(temporary_path, argv[1]))
    {
        file_remove(temporary_path);
        log_error("Failed to replace %s", argv[1]);
        return 1;
    }

    return 0;
}

// Writes the header and every resource to output_path. Returns false and logs on failure.
static bool pack_write_all(const char* output_path, int argc, char** argv)
{
    FILE* pack_file = file_open(output_path, "wb");
    if (!pack_file)
    {
        log_error("Failed to open output: %s", output_path);
        return false;
    }

    uint32_t entry_count = (uint32_t)(argc - FIRST_RESOURCE_ARGUMENT);
    if (!pack_write_header(pack_file, entry_count))
    {
        fclose(pack_file);
        log_error("Failed to write the pack header");
        return false;
    }

    for (int index = FIRST_RESOURCE_ARGUMENT; index < argc; ++index)
    {
        if (!pack_write_file(pack_file, argv[index]))
        {
            fclose(pack_file);
            return false;
        }
    }

    if (fclose(pack_file) != 0)
    {
        log_error("Failed to finish writing %s", output_path);
        return false;
    }

    return true;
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
    // Any case: X.WAV is audio too, or the engine would look for it as a texture.
    const char* extension = strrchr(path, '.');
    if (extension && pack_extension_is(extension, ".wav"))
    {
        return ResourceType::AUDIO;
    }

    if (extension && pack_extension_is(extension, ".cso"))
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

    // The engine finds resources by the exact path the game asks for, written with '/'.
    if (strchr(path, '\\'))
    {
        log_error("Resource path uses '\\'; write it with '/': %s", path);
        return false;
    }

    FILE* input = file_open(path, "rb");
    if (!input)
    {
        log_error("Missing resource: %s", path);
        return false;
    }

    uint64_t data_size = 0;
    if (!file_get_size(input, &data_size) || data_size == 0)
    {
        fclose(input);
        log_error("Resource is empty or unreadable: %s", path);
        return false;
    }

    uint32_t type = (uint32_t)pack_get_resource_type(path);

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

// Compares an extension to a lowercase one, ignoring case (portable, unlike _stricmp).
static bool pack_extension_is(const char* extension, const char* lowercase)
{
    while (*extension && *lowercase)
    {
        char character = *extension;
        if (character >= 'A' && character <= 'Z')
        {
            character = (char)(character - 'A' + 'a');
        }

        if (character != *lowercase)
        {
            return false;
        }

        extension += 1;
        lowercase += 1;
    }

    return *extension == 0 && *lowercase == 0;
}
