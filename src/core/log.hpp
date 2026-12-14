#pragma once

// Writes an info message to stderr, formatted like printf.
void log_info(const char* format, ...);

// Writes a warning message to stderr, formatted like printf.
void log_warning(const char* format, ...);

// Writes an error message to stderr, formatted like printf.
void log_error(const char* format, ...);

// Writes a command-line program's result to stdout, formatted like printf, with no prefix.
void log_output(const char* format, ...);
