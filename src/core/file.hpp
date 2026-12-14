#pragma once

#include <stdio.h>

// Opens a file with a UTF-8 path and an fopen mode string ("rb", "wb").
// Returns nullptr on failure. The caller closes it with fclose in the same function.
FILE* file_open(const char* path, const char* mode);

// Replaces target with source (moved, not copied); target need not exist. Paths are UTF-8.
// For writing a file safely: write a temporary file, then replace the real one with it.
// Returns false if the move fails; both files are then left as they were.
bool file_replace(const char* source, const char* target);

// Deletes the file at path (UTF-8). Returns false if it can't.
bool file_remove(const char* path);
