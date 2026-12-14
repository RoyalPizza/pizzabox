#include "core/log.hpp"

#include <stdarg.h>
#include <stdio.h>

enum class LogLevel
{
    INFO,
    WARNING,
    ERROR,
};

// Set by log_set_quiet; the log is one per program.
static bool log_quiet;

static void log_write(LogLevel level, const char* format, va_list args);
static const char* log_level_name(LogLevel level);

void log_info(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    log_write(LogLevel::INFO, format, args);
    va_end(args);
}

void log_warning(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    log_write(LogLevel::WARNING, format, args);
    va_end(args);
}

void log_error(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    log_write(LogLevel::ERROR, format, args);
    va_end(args);
}

void log_set_quiet(bool quiet)
{
    log_quiet = quiet;
}

void log_output(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(stdout, format, args);
    va_end(args);

    fprintf(stdout, "\n");
}

static void log_write(LogLevel level, const char* format, va_list args)
{
    if (log_quiet)
    {
        return;
    }

    fprintf(stderr, "[%s] ", log_level_name(level));
    vfprintf(stderr, format, args);
    fprintf(stderr, "\n");
}

static const char* log_level_name(LogLevel level)
{
    switch (level)
    {
        case LogLevel::INFO:
            return "info";

        case LogLevel::WARNING:
            return "warning";

        case LogLevel::ERROR:
            return "error";
    }

    return "unknown";
}
