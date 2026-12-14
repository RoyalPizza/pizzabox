#include "core/file.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <stdint.h>
#include <stdio.h>

constexpr int FILE_MAX_WIDE_PATH = 1024;
constexpr int FILE_MAX_WIDE_MODE = 8;

#ifdef _WIN32
static bool file_widen(const char* path, wchar_t* wide_path);
#endif

FILE* file_open(const char* path, const char* mode)
{
#ifdef _WIN32
    wchar_t wide_path[FILE_MAX_WIDE_PATH];
    wchar_t wide_mode[FILE_MAX_WIDE_MODE];

    if (!file_widen(path, wide_path))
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

bool file_get_size(FILE* file, uint64_t* size)
{
#ifdef _WIN32
    if (_fseeki64(file, 0, SEEK_END) != 0)
    {
        return false;
    }

    int64_t end = _ftelli64(file);
    if (end < 0 || _fseeki64(file, 0, SEEK_SET) != 0)
    {
        return false;
    }
#else
    if (fseeko(file, 0, SEEK_END) != 0)
    {
        return false;
    }

    int64_t end = (int64_t)ftello(file);
    if (end < 0 || fseeko(file, 0, SEEK_SET) != 0)
    {
        return false;
    }
#endif

    *size = (uint64_t)end;
    return true;
}

int64_t file_get_position(FILE* file)
{
#ifdef _WIN32
    return _ftelli64(file);
#else
    return (int64_t)ftello(file);
#endif
}

bool file_replace(const char* source, const char* target)
{
#ifdef _WIN32
    wchar_t wide_source[FILE_MAX_WIDE_PATH];
    wchar_t wide_target[FILE_MAX_WIDE_PATH];
    if (!file_widen(source, wide_source) || !file_widen(target, wide_target))
    {
        return false;
    }

    return MoveFileExW(wide_source, wide_target, MOVEFILE_REPLACE_EXISTING) != FALSE;
#else
    return rename(source, target) == 0;
#endif
}

bool file_remove(const char* path)
{
#ifdef _WIN32
    wchar_t wide_path[FILE_MAX_WIDE_PATH];
    return file_widen(path, wide_path) && DeleteFileW(wide_path) != FALSE;
#else
    return remove(path) == 0;
#endif
}

#ifdef _WIN32
// Converts a UTF-8 path to UTF-16 in a FILE_MAX_WIDE_PATH buffer. Returns false if it doesn't fit.
static bool file_widen(const char* path, wchar_t* wide_path)
{
    return MultiByteToWideChar(CP_UTF8, 0, path, -1, wide_path, FILE_MAX_WIDE_PATH) != 0;
}
#endif
