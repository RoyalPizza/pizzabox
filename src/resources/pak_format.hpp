#pragma once

#include <stdint.h>

// The .pak file layout, shared by the engine and tools/pack_resources.
// Header: magic, version, entry count (uint32_t each).
// Each entry: type (uint32_t), path length (uint32_t), data size (uint64_t), path bytes,
// data bytes.

constexpr uint32_t PAK_MAGIC = 0x4b504250;
constexpr uint32_t PAK_VERSION = 1;
constexpr uint32_t PAK_MAX_ENTRIES = 128;
constexpr uint32_t PAK_MAX_PATH_LENGTH = 128;

enum class ResourceType : uint32_t
{
    TEXTURE = 1,
    AUDIO = 2,
    SHADER = 3,
};
