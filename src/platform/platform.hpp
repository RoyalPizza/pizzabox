#pragma once

#include <stdint.h>

// Each OS implements these functions in its own file (platform_win32.cpp).
// The build script picks which file to compile.

// Keyboard keys, by physical position: each is named after the key in that spot on a US
// keyboard, whatever the player's layout. W is the key above S, so WASD movement works on French
// (ZQSD) and other layouts too. To show a key to the player, use platform_get_key_name, which
// gives the name in their layout. Game code turns keys into actions (input/input.hpp).
enum class PlatformKey
{
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    NUMBER_0, NUMBER_1, NUMBER_2, NUMBER_3, NUMBER_4,
    NUMBER_5, NUMBER_6, NUMBER_7, NUMBER_8, NUMBER_9,
    SPACE, ENTER, ESCAPE, TAB, BACKSPACE,
    LEFT, RIGHT, UP, DOWN,
    // DELETE_KEY, not DELETE: windows.h defines DELETE as a macro.
    INSERT, DELETE_KEY, HOME, END, PAGE_UP, PAGE_DOWN,
    GRAVE, MINUS, EQUALS, LEFT_BRACKET, RIGHT_BRACKET, BACKSLASH,
    SEMICOLON, APOSTROPHE, COMMA, PERIOD, SLASH,
    // The extra key beside left Shift on European (ISO) keyboards.
    INTERNATIONAL_BACKSLASH,
    CAPS_LOCK, SCROLL_LOCK, NUM_LOCK,
    // Windows only reports Print Screen being let go, never held, and Pause pressed and let go
    // at once: neither ever reads as down.
    PRINT_SCREEN,
    PAUSE, MENU,
    LEFT_SHIFT, RIGHT_SHIFT, LEFT_CONTROL, RIGHT_CONTROL, LEFT_ALT, RIGHT_ALT,
    // The Windows keys.
    LEFT_SUPER, RIGHT_SUPER,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    F13, F14, F15, F16, F17, F18, F19, F20, F21, F22, F23, F24,
    NUMPAD_0, NUMPAD_1, NUMPAD_2, NUMPAD_3, NUMPAD_4,
    NUMPAD_5, NUMPAD_6, NUMPAD_7, NUMPAD_8, NUMPAD_9,
    NUMPAD_DECIMAL, NUMPAD_DIVIDE, NUMPAD_MULTIPLY, NUMPAD_SUBTRACT, NUMPAD_ADD, NUMPAD_ENTER,
};

constexpr uint32_t PLATFORM_KEY_COUNT = (uint32_t)PlatformKey::NUMPAD_ENTER + 1;

// The longest key name platform_get_key_name writes, in bytes, with the terminating zero.
constexpr uint32_t PLATFORM_KEY_NAME_CAPACITY = 64;

enum class PlatformMouseButton
{
    LEFT,
    RIGHT,
    MIDDLE,
    // The side buttons many mice have (browsers use them for back and forward).
    BACK,
    FORWARD,
};

constexpr uint32_t PLATFORM_MOUSE_BUTTON_COUNT = (uint32_t)PlatformMouseButton::FORWARD + 1;

// Gamepads (through SDL3: Xbox, PlayStation, Switch and most others). Up to four; each keeps its
// slot while connected, and a new one takes the first free slot.
constexpr uint32_t PLATFORM_GAMEPAD_COUNT = 4;

// Buttons by position, not label: SOUTH is A on Xbox, Cross on PlayStation and B on Switch. Bind
// by position so the layout feels the same on every controller; show the label with the type.
enum class PlatformGamepadButton
{
    SOUTH,
    EAST,
    WEST,
    NORTH,
    BACK,
    GUIDE,
    START,
    LEFT_STICK,
    RIGHT_STICK,
    LEFT_SHOULDER,
    RIGHT_SHOULDER,
    DPAD_UP,
    DPAD_DOWN,
    DPAD_LEFT,
    DPAD_RIGHT,
};

constexpr uint32_t PLATFORM_GAMEPAD_BUTTON_COUNT = (uint32_t)PlatformGamepadButton::DPAD_RIGHT + 1;

// Sticks run -1 to 1 with y positive down (like the screen), after a deadzone: within 0.2 of the
// center they read 0, and the rest is spread over 0 to 1. Triggers run 0 to 1.
enum class PlatformGamepadAxis
{
    LEFT_X,
    LEFT_Y,
    RIGHT_X,
    RIGHT_Y,
    LEFT_TRIGGER,
    RIGHT_TRIGGER,
};

constexpr uint32_t PLATFORM_GAMEPAD_AXIS_COUNT = (uint32_t)PlatformGamepadAxis::RIGHT_TRIGGER + 1;

// The controller family, for on-screen button prompts.
enum class PlatformGamepadType
{
    OTHER,
    XBOX,
    PLAYSTATION,
    NINTENDO,
};

struct PlatformGamepad
{
    bool connected;
    PlatformGamepadType type;
    bool button_down[PLATFORM_GAMEPAD_BUTTON_COUNT];
    float axis[PLATFORM_GAMEPAD_AXIS_COUNT];
};

// Bytes of typed text one poll can hold, with the terminating zero. More typed in one frame is
// dropped.
constexpr uint32_t PLATFORM_TEXT_CAPACITY = 256;

// Raw input state, updated by platform_poll_events. Everything is "is it down right now";
// pressed and released are worked out by the game from the previous step's state.
struct PlatformInput
{
    bool key_down[PLATFORM_KEY_COUNT];
    bool mouse_button_down[PLATFORM_MOUSE_BUTTON_COUNT];
    int32_t mouse_x;
    int32_t mouse_y;

    // Whether the mouse is over the window's drawing area. mouse_x/y keep the last position seen
    // inside it (or outside, while a button is held and the mouse is captured).
    bool mouse_in_window;

    // Wheel notches turned since the previous poll; positive is away from the user.
    float mouse_wheel;

    // Text typed since the previous poll, UTF-8, zero-terminated; only while text input is on
    // (platform_set_text_input). Accents, other alphabets and the system's input tool for
    // Japanese, Chinese and Korean all arrive here as finished characters. Backspace, Enter and
    // the arrows are not text: read them as keys.
    char text[PLATFORM_TEXT_CAPACITY];
    uint32_t text_length;

    // Read while the window has focus; buttons read up and axes 0 while it doesn't.
    PlatformGamepad gamepads[PLATFORM_GAMEPAD_COUNT];
};

enum class PlatformWindowMode
{
    // A normal window with borders, sized by the game (platform_set_window_size) or the player.
    WINDOWED,
    // A window without borders covering its monitor. Stays visible and running while the player
    // uses another window or monitor, and alt-tab is instant.
    BORDERLESS_FULLSCREEN,
    // Covers the monitor like borderless, and the renderer takes the display for itself: also
    // call renderer_set_exclusive_fullscreen. Minimizes when focus is lost, and the game sleeps
    // until it is restored (like a console pausing on its home menu).
    EXCLUSIVE_FULLSCREEN,
};

struct PlatformDescription
{
    const char* title;
    // The drawing area's size in windowed mode, in pixels.
    int32_t width;
    int32_t height;
    // The mode the window starts in; WINDOWED if not set.
    PlatformWindowMode window_mode;
};

struct PlatformState
{
    void* instance_handle;
    void* window_handle;
    bool quit_requested;
    bool focused;
    bool text_input;
    bool cursor_hidden;
    bool cursor_confined;
    PlatformWindowMode window_mode;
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

// Switches the window between windowed, borderless fullscreen and exclusive fullscreen. Going back
// to windowed restores the window's last place and size. The new size arrives as a normal resize
// (width and height). For EXCLUSIVE_FULLSCREEN, also call renderer_set_exclusive_fullscreen(true),
// and (false) when leaving it; call the renderer first. Works while minimized too (the change
// shows when the window is restored). An unknown mode is refused.
void platform_set_window_mode(PlatformState* platform, PlatformWindowMode mode);

// Sets the windowed drawing area to width x height pixels (a settings menu). In a fullscreen mode
// it is kept for when the window goes back to windowed. Returns false for a size of 0 or less, or
// if Windows refuses.
bool platform_set_window_size(PlatformState* platform, int32_t width, int32_t height);

// Turns text input on (a name field, a chat box) or off (play). Off by default. While off, no
// text is collected and the system's input tool for Japanese, Chinese and Korean is switched
// off, so it can't open over the game when keys are pressed.
void platform_set_text_input(PlatformState* platform, bool enabled);

// Shows or hides the mouse cursor while it is over the window's drawing area (it shows over the
// borders and other windows). Shown by default. For games that draw their own cursor.
void platform_set_cursor_visible(PlatformState* platform, bool visible);

// Keeps the mouse cursor inside the window's drawing area while the window has focus (released on
// alt-tab, back on return), or lets it go. Off by default. For edge-scrolling strategy games and
// multi-monitor setups.
void platform_set_cursor_confined(PlatformState* platform, bool confined);

// Returns whether key is held down.
bool platform_is_key_down(const PlatformState& platform, PlatformKey key);

// Writes the key's name in the player's keyboard layout (e.g. "Q" for PlatformKey::A on a
// French keyboard) as UTF-8 into name, which holds capacity bytes (PLATFORM_KEY_NAME_CAPACITY is
// always enough). For rebinding menus and on-screen prompts. Returns false if Windows has no name
// for the key; name is then empty.
bool platform_get_key_name(PlatformKey key, char* name, uint32_t capacity);

// Returns whether button is held down.
bool platform_is_mouse_button_down(const PlatformState& platform, PlatformMouseButton button);

// Returns whether the window has keyboard focus. False after alt-tab or a click on another
// window; a game may pause or mute then. Keys and buttons read as up while unfocused.
bool platform_is_focused(const PlatformState& platform);

// Returns whether button is held on gamepad index (0 to PLATFORM_GAMEPAD_COUNT - 1); false if no
// gamepad is in that slot.
bool platform_is_gamepad_button_down(const PlatformState& platform,
                                     uint32_t index,
                                     PlatformGamepadButton button);

// Returns axis on gamepad index (see PlatformGamepadAxis for ranges); 0 if no gamepad is there.
float platform_get_gamepad_axis(const PlatformState& platform,
                                uint32_t index,
                                PlatformGamepadAxis axis);

// Rumbles gamepad index for seconds: low is the heavy (left) motor, high the light (right) one,
// each 0 to 1. A new call replaces the last; 0, 0 stops it. Returns false if there is no gamepad
// there or it can't rumble.
bool platform_set_gamepad_rumble(PlatformState* platform,
                                 uint32_t index,
                                 float low,
                                 float high,
                                 float seconds);

// Returns true once the window has been closed.
bool platform_should_quit(const PlatformState& platform);

// Returns the seconds since the previous call.
float platform_get_delta_seconds(PlatformState* platform);

// Returns the seconds since init.
double platform_get_seconds(const PlatformState& platform);

// Closes the window.
void platform_shutdown(PlatformState* platform);
