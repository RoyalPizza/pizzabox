#pragma once

#include "platform/platform.hpp"

#include <stdint.h>

// Actions, like Godot's Input Map: the game names what the player does ("jump", "confirm") and
// binds each action to any number of keys, mouse buttons, gamepad buttons and stick or trigger
// directions. Game code then asks about actions, never devices, so one action works from every
// device and players can rebind without code changes.
//
// The game numbers its actions itself, usually with an enum it casts to uint32_t:
//
//     enum class Action : uint32_t { JUMP, LEFT, RIGHT };
//     input_bind_key(&input, (uint32_t)Action::JUMP, PlatformKey::SPACE);
//     input_bind_gamepad_button(&input, (uint32_t)Action::JUMP, PlatformGamepadButton::SOUTH);
//     ...each frame, after platform_poll_events:
//     input_update(&input, platform);
//     if (input_is_pressed(input, (uint32_t)Action::JUMP)) { ... }
//
// Gamepads: every connected gamepad drives every action (one player). Bindings are set in code
// for now; loading them from a TOML file comes with the TOML parser.

constexpr uint32_t INPUT_MAX_ACTIONS = 64;
constexpr uint32_t INPUT_MAX_BINDINGS = 256;

// A stick direction or trigger past this counts as the action being down.
constexpr float INPUT_PRESS_THRESHOLD = 0.5f;

// The device the player used last, for on-screen prompts (a key, or a gamepad button picture).
enum class InputDevice
{
    KEYBOARD_MOUSE,
    GAMEPAD,
};

enum class InputBindingKind
{
    KEY,
    MOUSE_BUTTON,
    GAMEPAD_BUTTON,
    GAMEPAD_AXIS,
};

struct InputBinding
{
    uint32_t action;
    InputBindingKind kind;
    // A PlatformKey, PlatformMouseButton, PlatformGamepadButton or PlatformGamepadAxis.
    uint32_t code;
    // GAMEPAD_AXIS only: 1 for the positive direction (right, down, pulled), -1 for negative.
    float direction;
};

// Zero-initialize it (InputState input = {};), bind, then call input_update every frame.
struct InputState
{
    InputBinding bindings[INPUT_MAX_BINDINGS];
    uint32_t binding_count;

    // Per action, this frame and the last: 0 to 1 (the strongest binding), and whether down.
    float value[INPUT_MAX_ACTIONS];
    bool down[INPUT_MAX_ACTIONS];
    bool was_down[INPUT_MAX_ACTIONS];

    InputDevice last_device;
    int32_t last_mouse_x;
    int32_t last_mouse_y;
};

// Bind action to a keyboard key, mouse button, gamepad button, or one direction of a gamepad
// stick or trigger (direction 1 or -1). An action can have many bindings. Each returns false (and
// logs) if action is INPUT_MAX_ACTIONS or more, the key, button or axis isn't one, or all
// INPUT_MAX_BINDINGS are used.
bool input_bind_key(InputState* input, uint32_t action, PlatformKey key);
bool input_bind_mouse_button(InputState* input, uint32_t action, PlatformMouseButton button);
bool input_bind_gamepad_button(InputState* input, uint32_t action, PlatformGamepadButton button);
bool input_bind_gamepad_axis(InputState* input,
                             uint32_t action,
                             PlatformGamepadAxis axis,
                             float direction);

// Removes every binding of action (to rebind it).
void input_clear_action(InputState* input, uint32_t action);

// Reads every binding from the platform's input. Call once per frame, after platform_poll_events
// and before the game's update reads actions.
void input_update(InputState* input, const PlatformState& platform);

// Whether action is held this frame.
bool input_is_down(const InputState& input, uint32_t action);

// Whether action went down this frame (it wasn't down last frame).
bool input_is_pressed(const InputState& input, uint32_t action);

// Whether action came up this frame.
bool input_is_released(const InputState& input, uint32_t action);

// How far action is held, 0 to 1: 1 for a key or button, partway for a stick or trigger. For
// smooth movement: value(RIGHT) - value(LEFT).
float input_get_value(const InputState& input, uint32_t action);

// The device the player used last: a gamepad once any gamepad button or stick is used, the
// keyboard and mouse once a key, mouse button, the wheel or a mouse move is.
InputDevice input_get_last_device(const InputState& input);
