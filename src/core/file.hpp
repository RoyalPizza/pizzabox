#pragma once

#include <stdint.h>
#include <stdio.h>

// Opens a file with a UTF-8 path and an fopen mode string ("rb", "wb").
// Returns nullptr on failure. The caller closes it with fclose in the same function.
FILE* file_open(const char* path, const char* mode);

// Gets an open file's size in bytes (64-bit, so files past 2 GB work) and moves it back to the
// start. Returns false if the size can't be read.
bool file_get_size(FILE* file, uint64_t* size);

// Returns the open file's position in bytes (64-bit), or -1 if it can't be read.
int64_t file_get_position(FILE* file);

// Replaces target with source (moved, not copied); target need not exist. Paths are UTF-8.
// For writing a file safely: write a temporary file, then replace the real one with it.
// Returns false if the move fails; both files are then left as they were.
bool file_replace(const char* source, const char* target);

// Deletes the file at path (UTF-8). Returns false if it can't.
bool file_remove(const char* path);
