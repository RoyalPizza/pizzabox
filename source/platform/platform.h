#ifndef PIZZABOX_PLATFORM_H
#define PIZZABOX_PLATFORM_H

#include "../core/common.h"

struct Platform_Desc
{
    const char* title;
    i32 width;
    i32 height;
};

struct Platform_State
{
    void* instance_handle;
    void* window_handle;
    bool quit_requested;
    i32 width;
    i32 height;
    i64 performance_frequency;
    i64 start_counter;
    i64 last_counter;
};

struct Platform_Api
{
    bool (*init)(Platform_State* platform, const Platform_Desc* desc);
    void (*poll_events)(Platform_State* platform);
    bool (*should_quit)(Platform_State* platform);
    f32 (*get_delta_seconds)(Platform_State* platform);
    f64 (*get_seconds)(Platform_State* platform);
    void (*shutdown)(Platform_State* platform);
};

Platform_Api Platform_GetWin32Api(void);

#endif
