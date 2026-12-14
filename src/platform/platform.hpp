#pragma once

#include <stdint.h>

// Each OS implements these functions in its own file (platform_win32.cpp).
// The build script picks which file to compile.

struct PlatformDescription
{
    const char* title;
    int32_t width;
    int32_t height;
};

struct PlatformState
{
    void* instance_handle;
    void* window_handle;
    bool quit_requested;
    int32_t width;
    int32_t height;
    int64_t performance_frequency;
    int64_t start_counter;
    int64_t last_counter;
};

// Creates the window, hidden, and starts the timers. Returns false if the window can't be
// created. Call platform_show_window once there is something to show.
bool platform_init(PlatformState* platform, const PlatformDescription& description);

// Shows the window.
void platform_show_window(PlatformState* platform);

// Handles all pending window messages.
void platform_poll_events(PlatformState* platform);

// Sleeps until the next window message arrives. Use while there is nothing to draw.
void platform_wait_for_events(PlatformState* platform);

// Returns true once the window has been closed.
bool platform_should_quit(const PlatformState& platform);

// Returns the seconds since the previous call.
float platform_get_delta_seconds(PlatformState* platform);

// Returns the seconds since init.
double platform_get_seconds(const PlatformState& platform);

// Closes the window.
void platform_shutdown(PlatformState* platform);
