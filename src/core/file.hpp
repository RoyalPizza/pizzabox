#pragma once

#include <stdio.h>

// Opens a file with a UTF-8 path and an fopen mode string ("rb", "wb").
// Returns nullptr on failure. The caller closes it with fclose in the same function.
FILE* file_open(const char* path, const char* mode);
