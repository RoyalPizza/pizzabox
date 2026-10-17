#ifndef PIZZABOX_LOG_H
#define PIZZABOX_LOG_H

enum Log_Level
{
    LOG_LEVEL_INFO,
    LOG_LEVEL_WARN,
    LOG_LEVEL_ERROR,
};

void Log_Message(Log_Level level, const char* format, ...);

#define LOG_INFO(...) Log_Message(LOG_LEVEL_INFO, __VA_ARGS__)
#define LOG_WARN(...) Log_Message(LOG_LEVEL_WARN, __VA_ARGS__)
#define LOG_ERROR(...) Log_Message(LOG_LEVEL_ERROR, __VA_ARGS__)

#endif
