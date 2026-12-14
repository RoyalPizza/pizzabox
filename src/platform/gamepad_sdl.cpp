#include "platform/gamepad_sdl.hpp"

#include "core/log.hpp"

#include <SDL3/SDL.h>

#include <math.h>
#include <stdint.h>

// Stick values within this distance of the center read as 0 (worn sticks rest a little off).
constexpr float GAMEPAD_STICK_DEADZONE = 0.2f;
constexpr float GAMEPAD_AXIS_SCALE = 32767.0f;
constexpr float GAMEPAD_RUMBLE_SCALE = 65535.0f;
constexpr float MILLISECONDS_PER_SECOND = 1000.0f;

// The longest rumble: a day, far past any use and well inside SDL's 32-bit milliseconds.
constexpr float GAMEPAD_MAX_RUMBLE_SECONDS = 86400.0f;

// SDL's button and axis for each PlatformGamepadButton and PlatformGamepadAxis, in their order.
constexpr SDL_GamepadButton GAMEPAD_SDL_BUTTONS[] = {
    SDL_GAMEPAD_BUTTON_SOUTH,
    SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_BACK,
    SDL_GAMEPAD_BUTTON_GUIDE,
    SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_LEFT_STICK,
    SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_DPAD_UP,
    SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT,
    SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
};

static_assert(sizeof(GAMEPAD_SDL_BUTTONS) / sizeof(GAMEPAD_SDL_BUTTONS[0]) ==
                  PLATFORM_GAMEPAD_BUTTON_COUNT,
              "every PlatformGamepadButton needs an SDL button");

constexpr SDL_GamepadAxis GAMEPAD_SDL_AXES[] = {
    SDL_GAMEPAD_AXIS_LEFTX,
    SDL_GAMEPAD_AXIS_LEFTY,
    SDL_GAMEPAD_AXIS_RIGHTX,
    SDL_GAMEPAD_AXIS_RIGHTY,
    SDL_GAMEPAD_AXIS_LEFT_TRIGGER,
    SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
};

static_assert(sizeof(GAMEPAD_SDL_AXES) / sizeof(GAMEPAD_SDL_AXES[0]) ==
                  PLATFORM_GAMEPAD_AXIS_COUNT,
              "every PlatformGamepadAxis needs an SDL axis");

// The open gamepad in each slot, and its SDL id; nullptr for an empty slot.
static SDL_Gamepad* gamepad_slots[PLATFORM_GAMEPAD_COUNT];
static SDL_JoystickID gamepad_ids[PLATFORM_GAMEPAD_COUNT];
static bool gamepad_ready;

static void gamepad_sdl_add(SDL_JoystickID id);
static void gamepad_sdl_remove(SDL_JoystickID id);
static void gamepad_sdl_read(SDL_Gamepad* gamepad, PlatformGamepad* state);
static void gamepad_sdl_apply_deadzone(float* x, float* y);
static PlatformGamepadType gamepad_sdl_type(SDL_Gamepad* gamepad);
static float gamepad_sdl_unit(float value);

bool gamepad_sdl_init()
{
    // SDL has no window of its own here, so it would treat the program as never focused and drop
    // all input. Focus is handled by the platform instead (gamepad_sdl_update).
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD))
    {
        log_warning("Gamepads are unavailable: SDL could not start (%s)", SDL_GetError());
        return false;
    }

    for (uint32_t index = 0; index < PLATFORM_GAMEPAD_COUNT; ++index)
    {
        gamepad_slots[index] = nullptr;
        gamepad_ids[index] = 0;
    }

    gamepad_ready = true;
    log_info("SDL %d.%d.%d gamepad support started", SDL_MAJOR_VERSION, SDL_MINOR_VERSION,
             SDL_MICRO_VERSION);
    return true;
}

void gamepad_sdl_update(PlatformInput* input, bool focused)
{
    if (!gamepad_ready)
    {
        return;
    }

    // Pumping also updates every gamepad's state.
    SDL_Event event = {};
    while (SDL_PollEvent(&event))
    {
        switch (event.type)
        {
            case SDL_EVENT_GAMEPAD_ADDED:
                gamepad_sdl_add(event.gdevice.which);
                break;

            case SDL_EVENT_GAMEPAD_REMOVED:
                gamepad_sdl_remove(event.gdevice.which);
                break;

            default:
                break;
        }
    }

    for (uint32_t index = 0; index < PLATFORM_GAMEPAD_COUNT; ++index)
    {
        PlatformGamepad* state = &input->gamepads[index];
        *state = {};
        SDL_Gamepad* gamepad = gamepad_slots[index];
        if (!gamepad)
        {
            continue;
        }

        state->connected = true;
        state->type = gamepad_sdl_type(gamepad);
        if (focused)
        {
            gamepad_sdl_read(gamepad, state);
        }
    }
}

void gamepad_sdl_shutdown()
{
    if (!gamepad_ready)
    {
        return;
    }

    for (uint32_t index = 0; index < PLATFORM_GAMEPAD_COUNT; ++index)
    {
        if (gamepad_slots[index])
        {
            SDL_CloseGamepad(gamepad_slots[index]);
            gamepad_slots[index] = nullptr;
        }
    }

    SDL_Quit();
    gamepad_ready = false;
}

bool platform_is_gamepad_button_down(const PlatformState& platform,
                                     uint32_t index,
                                     PlatformGamepadButton button)
{
    if (index >= PLATFORM_GAMEPAD_COUNT || (uint32_t)button >= PLATFORM_GAMEPAD_BUTTON_COUNT)
    {
        return false;
    }

    return platform.input.gamepads[index].button_down[(uint32_t)button];
}

float platform_get_gamepad_axis(const PlatformState& platform,
                                uint32_t index,
                                PlatformGamepadAxis axis)
{
    if (index >= PLATFORM_GAMEPAD_COUNT || (uint32_t)axis >= PLATFORM_GAMEPAD_AXIS_COUNT)
    {
        return 0.0f;
    }

    return platform.input.gamepads[index].axis[(uint32_t)axis];
}

bool platform_set_gamepad_rumble(PlatformState* platform,
                                 uint32_t index,
                                 float low,
                                 float high,
                                 float seconds)
{
    (void)platform;
    if (index >= PLATFORM_GAMEPAD_COUNT || !gamepad_slots[index])
    {
        return false;
    }

    Uint16 low_strength = (Uint16)(gamepad_sdl_unit(low) * GAMEPAD_RUMBLE_SCALE);
    Uint16 high_strength = (Uint16)(gamepad_sdl_unit(high) * GAMEPAD_RUMBLE_SCALE);
    // Clamped before converting: a float past the integer's range converts to anything. NaN
    // fails seconds >= 0 and gives 0.
    float clamped_seconds = seconds >= 0.0f ? fminf(seconds, GAMEPAD_MAX_RUMBLE_SECONDS) : 0.0f;
    Uint32 milliseconds = (Uint32)(clamped_seconds * MILLISECONDS_PER_SECOND);
    return SDL_RumbleGamepad(gamepad_slots[index], low_strength, high_strength, milliseconds);
}

// Opens a connected gamepad into the first free slot. A fifth is left unopened.
static void gamepad_sdl_add(SDL_JoystickID id)
{
    for (uint32_t index = 0; index < PLATFORM_GAMEPAD_COUNT; ++index)
    {
        if (gamepad_slots[index])
        {
            continue;
        }

        SDL_Gamepad* gamepad = SDL_OpenGamepad(id);
        if (!gamepad)
        {
            log_warning("A gamepad could not be opened (%s)", SDL_GetError());
            return;
        }

        gamepad_slots[index] = gamepad;
        gamepad_ids[index] = id;
        log_info("Gamepad %u connected: %s", index, SDL_GetGamepadName(gamepad));
        return;
    }

    log_warning("A gamepad was connected, but all %u slots are taken", PLATFORM_GAMEPAD_COUNT);
}

static void gamepad_sdl_remove(SDL_JoystickID id)
{
    for (uint32_t index = 0; index < PLATFORM_GAMEPAD_COUNT; ++index)
    {
        if (gamepad_slots[index] && gamepad_ids[index] == id)
        {
            SDL_CloseGamepad(gamepad_slots[index]);
            gamepad_slots[index] = nullptr;
            gamepad_ids[index] = 0;
            log_info("Gamepad %u disconnected", index);
            return;
        }
    }
}

static void gamepad_sdl_read(SDL_Gamepad* gamepad, PlatformGamepad* state)
{
    for (uint32_t button = 0; button < PLATFORM_GAMEPAD_BUTTON_COUNT; ++button)
    {
        state->button_down[button] = SDL_GetGamepadButton(gamepad, GAMEPAD_SDL_BUTTONS[button]);
    }

    for (uint32_t axis = 0; axis < PLATFORM_GAMEPAD_AXIS_COUNT; ++axis)
    {
        float value = (float)SDL_GetGamepadAxis(gamepad, GAMEPAD_SDL_AXES[axis]);
        state->axis[axis] = fmaxf(value / GAMEPAD_AXIS_SCALE, -1.0f);
    }

    gamepad_sdl_apply_deadzone(&state->axis[(uint32_t)PlatformGamepadAxis::LEFT_X],
                               &state->axis[(uint32_t)PlatformGamepadAxis::LEFT_Y]);
    gamepad_sdl_apply_deadzone(&state->axis[(uint32_t)PlatformGamepadAxis::RIGHT_X],
                               &state->axis[(uint32_t)PlatformGamepadAxis::RIGHT_Y]);
}

// A round deadzone: the stick's distance from the center, less the deadzone, spread over 0 to 1,
// in the stick's direction. Round, so diagonals aren't cut the way a per-axis deadzone cuts them.
static void gamepad_sdl_apply_deadzone(float* x, float* y)
{
    float length = sqrtf(*x * *x + *y * *y);
    if (length <= GAMEPAD_STICK_DEADZONE)
    {
        *x = 0.0f;
        *y = 0.0f;
        return;
    }

    float past_deadzone = (length - GAMEPAD_STICK_DEADZONE) / (1.0f - GAMEPAD_STICK_DEADZONE);
    float scaled = fminf(past_deadzone, 1.0f);
    *x = *x / length * scaled;
    *y = *y / length * scaled;
}

static PlatformGamepadType gamepad_sdl_type(SDL_Gamepad* gamepad)
{
    switch (SDL_GetGamepadType(gamepad))
    {
        case SDL_GAMEPAD_TYPE_XBOX360:
        case SDL_GAMEPAD_TYPE_XBOXONE:
            return PlatformGamepadType::XBOX;

        case SDL_GAMEPAD_TYPE_PS3:
        case SDL_GAMEPAD_TYPE_PS4:
        case SDL_GAMEPAD_TYPE_PS5:
            return PlatformGamepadType::PLAYSTATION;

        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
            return PlatformGamepadType::NINTENDO;

        // SDL's list is open (it grows with new controllers).
        default:
            return PlatformGamepadType::OTHER;
    }
}

// Clamps value to 0..1; NaN gives 0.
static float gamepad_sdl_unit(float value)
{
    return value >= 0.0f ? fminf(value, 1.0f) : 0.0f;
}
