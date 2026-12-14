#include "input/input.hpp"

#include "core/log.hpp"

#include <math.h>
#include <stdint.h>

static bool input_add_binding(InputState* input,
                              uint32_t action,
                              InputBindingKind kind,
                              uint32_t code,
                              float direction);
static float input_read_binding(const InputBinding& binding, const PlatformState& platform);
static float input_read_gamepad_axis(const PlatformState& platform,
                                     PlatformGamepadAxis axis,
                                     float direction);
static void input_update_last_device(InputState* input, const PlatformState& platform);
static bool input_any_gamepad_used(const PlatformState& platform);
static bool input_any_keyboard_mouse_used(const InputState& input, const PlatformState& platform);

bool input_bind_key(InputState* input, uint32_t action, PlatformKey key)
{
    return input_add_binding(input, action, InputBindingKind::KEY, (uint32_t)key, 1.0f);
}

bool input_bind_mouse_button(InputState* input, uint32_t action, PlatformMouseButton button)
{
    return input_add_binding(input, action, InputBindingKind::MOUSE_BUTTON, (uint32_t)button,
                             1.0f);
}

bool input_bind_gamepad_button(InputState* input, uint32_t action, PlatformGamepadButton button)
{
    return input_add_binding(input, action, InputBindingKind::GAMEPAD_BUTTON, (uint32_t)button,
                             1.0f);
}

bool input_bind_gamepad_axis(InputState* input,
                             uint32_t action,
                             PlatformGamepadAxis axis,
                             float direction)
{
    float sign = direction < 0.0f ? -1.0f : 1.0f;
    return input_add_binding(input, action, InputBindingKind::GAMEPAD_AXIS, (uint32_t)axis, sign);
}

void input_clear_action(InputState* input, uint32_t action)
{
    uint32_t kept = 0;
    for (uint32_t index = 0; index < input->binding_count; ++index)
    {
        if (input->bindings[index].action != action)
        {
            input->bindings[kept] = input->bindings[index];
            kept += 1;
        }
    }
    input->binding_count = kept;
}

void input_update(InputState* input, const PlatformState& platform)
{
    for (uint32_t action = 0; action < INPUT_MAX_ACTIONS; ++action)
    {
        input->was_down[action] = input->down[action];
        input->value[action] = 0.0f;
    }

    for (uint32_t index = 0; index < input->binding_count; ++index)
    {
        const InputBinding& binding = input->bindings[index];
        float value = input_read_binding(binding, platform);
        input->value[binding.action] = fmaxf(input->value[binding.action], value);
    }

    for (uint32_t action = 0; action < INPUT_MAX_ACTIONS; ++action)
    {
        input->down[action] = input->value[action] >= INPUT_PRESS_THRESHOLD;
    }

    input_update_last_device(input, platform);
}

bool input_is_down(const InputState& input, uint32_t action)
{
    return action < INPUT_MAX_ACTIONS && input.down[action];
}

bool input_is_pressed(const InputState& input, uint32_t action)
{
    return action < INPUT_MAX_ACTIONS && input.down[action] && !input.was_down[action];
}

bool input_is_released(const InputState& input, uint32_t action)
{
    return action < INPUT_MAX_ACTIONS && !input.down[action] && input.was_down[action];
}

float input_get_value(const InputState& input, uint32_t action)
{
    return action < INPUT_MAX_ACTIONS ? input.value[action] : 0.0f;
}

InputDevice input_get_last_device(const InputState& input)
{
    return input.last_device;
}

static bool input_add_binding(InputState* input,
                              uint32_t action,
                              InputBindingKind kind,
                              uint32_t code,
                              float direction)
{
    if (action >= INPUT_MAX_ACTIONS)
    {
        log_warning("Action %u can't be bound: actions go up to %u", action,
                    INPUT_MAX_ACTIONS - 1);
        return false;
    }

    // A code past its list (bad data, a wrong cast) would read past the platform's arrays.
    uint32_t code_count = 0;
    switch (kind)
    {
        case InputBindingKind::KEY:
            code_count = PLATFORM_KEY_COUNT;
            break;

        case InputBindingKind::MOUSE_BUTTON:
            code_count = PLATFORM_MOUSE_BUTTON_COUNT;
            break;

        case InputBindingKind::GAMEPAD_BUTTON:
            code_count = PLATFORM_GAMEPAD_BUTTON_COUNT;
            break;

        case InputBindingKind::GAMEPAD_AXIS:
            code_count = PLATFORM_GAMEPAD_AXIS_COUNT;
            break;
    }

    if (code >= code_count)
    {
        log_warning("Action %u can't be bound: %u is not a valid key, button or axis", action,
                    code);
        return false;
    }

    if (input->binding_count >= INPUT_MAX_BINDINGS)
    {
        log_warning("Action %u can't be bound: all %u bindings are used", action,
                    INPUT_MAX_BINDINGS);
        return false;
    }

    InputBinding* binding = &input->bindings[input->binding_count];
    binding->action = action;
    binding->kind = kind;
    binding->code = code;
    binding->direction = direction;
    input->binding_count += 1;
    return true;
}

// Returns how far the binding is held, 0 to 1.
static float input_read_binding(const InputBinding& binding, const PlatformState& platform)
{
    switch (binding.kind)
    {
        case InputBindingKind::KEY:
            return platform_is_key_down(platform, (PlatformKey)binding.code) ? 1.0f : 0.0f;

        case InputBindingKind::MOUSE_BUTTON:
        {
            PlatformMouseButton button = (PlatformMouseButton)binding.code;
            return platform_is_mouse_button_down(platform, button) ? 1.0f : 0.0f;
        }

        case InputBindingKind::GAMEPAD_BUTTON:
            for (uint32_t index = 0; index < PLATFORM_GAMEPAD_COUNT; ++index)
            {
                PlatformGamepadButton button = (PlatformGamepadButton)binding.code;
                if (platform_is_gamepad_button_down(platform, index, button))
                {
                    return 1.0f;
                }
            }
            return 0.0f;

        case InputBindingKind::GAMEPAD_AXIS:
            return input_read_gamepad_axis(platform, (PlatformGamepadAxis)binding.code,
                                           binding.direction);
    }

    return 0.0f;
}

// The furthest any gamepad holds axis in direction, 0 to 1.
static float input_read_gamepad_axis(const PlatformState& platform,
                                     PlatformGamepadAxis axis,
                                     float direction)
{
    float strongest = 0.0f;
    for (uint32_t index = 0; index < PLATFORM_GAMEPAD_COUNT; ++index)
    {
        float value = platform_get_gamepad_axis(platform, index, axis) * direction;
        strongest = fmaxf(strongest, value);
    }
    return strongest;
}

static void input_update_last_device(InputState* input, const PlatformState& platform)
{
    if (input_any_gamepad_used(platform))
    {
        input->last_device = InputDevice::GAMEPAD;
    }
    else if (input_any_keyboard_mouse_used(*input, platform))
    {
        input->last_device = InputDevice::KEYBOARD_MOUSE;
    }

    input->last_mouse_x = platform.input.mouse_x;
    input->last_mouse_y = platform.input.mouse_y;
}

static bool input_any_gamepad_used(const PlatformState& platform)
{
    for (const PlatformGamepad& gamepad : platform.input.gamepads)
    {
        for (bool down : gamepad.button_down)
        {
            if (down)
            {
                return true;
            }
        }

        // Past the threshold, so a trigger resting slightly pulled doesn't count.
        for (float value : gamepad.axis)
        {
            if (fabsf(value) >= INPUT_PRESS_THRESHOLD)
            {
                return true;
            }
        }
    }
    return false;
}

static bool input_any_keyboard_mouse_used(const InputState& input, const PlatformState& platform)
{
    const PlatformInput& state = platform.input;
    bool mouse_moved = state.mouse_x != input.last_mouse_x || state.mouse_y != input.last_mouse_y;
    if (mouse_moved || state.mouse_wheel != 0.0f)
    {
        return true;
    }

    for (bool down : state.key_down)
    {
        if (down)
        {
            return true;
        }
    }

    for (bool down : state.mouse_button_down)
    {
        if (down)
        {
            return true;
        }
    }
    return false;
}
