#include "core/file.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <stdio.h>

constexpr int FILE_MAX_WIDE_PATH = 1024;
constexpr int FILE_MAX_WIDE_MODE = 8;

FILE* file_open(const char* path, const char* mode)
{
#ifdef _WIN32
    wchar_t wide_path[FILE_MAX_WIDE_PATH];
    wchar_t wide_mode[FILE_MAX_WIDE_MODE];

    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide_path, FILE_MAX_WIDE_PATH) == 0)
    {
        return nullptr;
    }

    if (MultiByteToWideChar(CP_UTF8, 0, mode, -1, wide_mode, FILE_MAX_WIDE_MODE) == 0)
    {
        return nullptr;
    }

    FILE* file = nullptr;
    if (_wfopen_s(&file, wide_path, wide_mode) != 0)
    {
        return nullptr;
    }

    return file;
#else
    return fopen(path, mode);
#endif
}
