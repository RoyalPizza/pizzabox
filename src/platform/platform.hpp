#pragma once

#include <stdint.h>

// Each OS implements these functions in its own file (platform_win32.cpp).
// The build script picks which file to compile.

// Keyboard keys the platform reports. Game code turns these into actions.
enum class PlatformKey
{
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    NUMBER_0, NUMBER_1, NUMBER_2, NUMBER_3, NUMBER_4,
    NUMBER_5, NUMBER_6, NUMBER_7, NUMBER_8, NUMBER_9,
    SPACE, ENTER, ESCAPE, TAB, BACKSPACE,
    LEFT, RIGHT, UP, DOWN,
    SHIFT, CONTROL, ALT,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
};

constexpr uint32_t PLATFORM_KEY_COUNT = (uint32_t)PlatformKey::F12 + 1;

enum class PlatformMouseButton
{
    LEFT,
    RIGHT,
    MIDDLE,
};

constexpr uint32_t PLATFORM_MOUSE_BUTTON_COUNT = (uint32_t)PlatformMouseButton::MIDDLE + 1;

// Raw input state, updated by platform_poll_events. Everything is "is it down right now";
// pressed and released are worked out by the game from the previous step's state.
struct PlatformInput
{
    bool key_down[PLATFORM_KEY_COUNT];
    bool mouse_button_down[PLATFORM_MOUSE_BUTTON_COUNT];
    int32_t mouse_x;
    int32_t mouse_y;

    // Wheel notches turned since the previous poll; positive is away from the user.
    float mouse_wheel;
};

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
    bool focused;
    int32_t width;
    int32_t height;
    int64_t performance_frequency;
    int64_t start_counter;
    int64_t last_counter;
    PlatformInput input;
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

// Returns whether key is held down.
bool platform_is_key_down(const PlatformState& platform, PlatformKey key);

// Returns whether button is held down.
bool platform_is_mouse_button_down(const PlatformState& platform, PlatformMouseButton button);

// Returns whether the window has keyboard focus. False after alt-tab or a click on another
// window; a game may pause or mute then. Keys and buttons read as up while unfocused.
bool platform_is_focused(const PlatformState& platform);

// Returns true once the window has been closed.
bool platform_should_quit(const PlatformState& platform);

// Returns the seconds since the previous call.
float platform_get_delta_seconds(PlatformState* platform);

// Returns the seconds since init.
double platform_get_seconds(const PlatformState& platform);

// Closes the window.
void platform_shutdown(PlatformState* platform);
