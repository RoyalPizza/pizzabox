#include "log.h"

#include <stdarg.h>
#include <stdio.h>

void Log_Message(Log_Level level, const char* format, ...)
{
    const char* prefix = "info";

    if (level == LOG_LEVEL_WARN)
    {
        prefix = "warn";
    }
    else if (level == LOG_LEVEL_ERROR)
    {
        prefix = "error";
    }

    printf("[%s] ", prefix);

    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);

    printf("\n");
}
