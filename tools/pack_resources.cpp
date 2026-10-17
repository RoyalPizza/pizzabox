#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;

static const u32 PAK_MAGIC = 0x4b504250;
static const u32 PAK_VERSION = 1;
static const u32 RESOURCE_TYPE_TEXTURE = 1;
static const u32 RESOURCE_TYPE_AUDIO = 2;

static bool Tool_WriteExact(FILE* file, const void* data, u64 size)
{
    return fwrite(data, 1, (size_t)size, file) == size;
}

static u32 Tool_GetResourceType(const char* path)
{
    const char* extension = strrchr(path, '.');
    if (extension && strcmp(extension, ".wav") == 0)
    {
        return RESOURCE_TYPE_AUDIO;
    }

    return RESOURCE_TYPE_TEXTURE;
}

static bool Tool_WriteFileToPack(FILE* pack_file, const char* path)
{
    FILE* input = 0;
    fopen_s(&input, path, "rb");

    if (!input)
    {
        printf("missing resource: %s\n", path);
        return false;
    }

    fseek(input, 0, SEEK_END);
    long file_size = ftell(input);
    fseek(input, 0, SEEK_SET);

    if (file_size <= 0)
    {
        fclose(input);
        return false;
    }

    u32 type = Tool_GetResourceType(path);
    u32 path_length = (u32)strlen(path);
    u64 data_size = (u64)file_size;

    if (!Tool_WriteExact(pack_file, &type, sizeof(type)) ||
        !Tool_WriteExact(pack_file, &path_length, sizeof(path_length)) ||
        !Tool_WriteExact(pack_file, &data_size, sizeof(data_size)) ||
        !Tool_WriteExact(pack_file, path, path_length))
    {
        fclose(input);
        return false;
    }

    char buffer[4096];
    u64 remaining = data_size;

    while (remaining > 0)
    {
        u64 to_read = remaining;
        if (to_read > sizeof(buffer))
        {
            to_read = sizeof(buffer);
        }

        size_t read_count = fread(buffer, 1, (size_t)to_read, input);
        if (read_count == 0)
        {
            fclose(input);
            return false;
        }

        if (!Tool_WriteExact(pack_file, buffer, read_count))
        {
            fclose(input);
            return false;
        }

        remaining -= read_count;
    }

    fclose(input);
    printf("packed %s (%llu bytes)\n", path, data_size);
    return true;
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        printf("usage: pack_resources <output.pak> <resource> [resource...]\n");
        return 1;
    }

    FILE* pack_file = 0;
    fopen_s(&pack_file, argv[1], "wb");

    if (!pack_file)
    {
        printf("failed to open output: %s\n", argv[1]);
        return 1;
    }

    u32 entry_count = (u32)(argc - 2);

    if (!Tool_WriteExact(pack_file, &PAK_MAGIC, sizeof(PAK_MAGIC)) ||
        !Tool_WriteExact(pack_file, &PAK_VERSION, sizeof(PAK_VERSION)) ||
        !Tool_WriteExact(pack_file, &entry_count, sizeof(entry_count)))
    {
        fclose(pack_file);
        return 1;
    }

    for (int index = 2; index < argc; ++index)
    {
        if (!Tool_WriteFileToPack(pack_file, argv[index]))
        {
            fclose(pack_file);
            return 1;
        }
    }

    fclose(pack_file);
    return 0;
}
