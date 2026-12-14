#pragma once

#include "platform/platform.hpp"

// Gamepads through SDL3, for the platform files (platform_win32.cpp) only; games use the
// platform_*gamepad* calls in platform.hpp. This module is the only engine code that includes
// SDL. SDL is used for gamepads alone: the window, keyboard and mouse stay the platform's own.

// Starts SDL's gamepad support. Returns false if it can't; there are no gamepads then.
bool gamepad_sdl_init();

// Takes in gamepads connected or removed since the last call and reads every gamepad's buttons
// and axes into input. With focused false, buttons read up and axes 0.
void gamepad_sdl_update(PlatformInput* input, bool focused);

// Closes every gamepad and stops SDL.
void gamepad_sdl_shutdown();
