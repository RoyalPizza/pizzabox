#pragma once

#include <stdint.h>

// Writes an info message to stderr, formatted like printf.
void log_info(const char* format, ...);

// Writes a warning message to stderr, formatted like printf.
void log_warning(const char* format, ...);

// Writes an error message to stderr, formatted like printf.
void log_error(const char* format, ...);

// Writes a command-line program's result to stdout, formatted like printf, with no prefix.
void log_output(const char* format, ...);

// Turns info, warning and error messages off (true) or back on. For tests that cause thousands of
// expected errors on purpose. log_output is never silenced.
void log_set_quiet(bool quiet);

// Returns how many warnings and errors were logged since the program started, including those
// silenced by log_set_quiet. Tests use it to check that work logged no problems.
uint32_t log_get_problem_count();
