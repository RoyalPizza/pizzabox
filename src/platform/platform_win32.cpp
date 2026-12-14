#include "platform/platform.hpp"

#include "core/log.hpp"
#include "platform/gamepad_sdl.hpp"

#include <windows.h>
#include <imm.h>
#include <windowsx.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

constexpr int WIN32_MAX_TITLE_LENGTH = 256;

// The low 4 bits of a WM_SYSCOMMAND wparam are used by Windows itself.
constexpr WPARAM SYSCOMMAND_MASK = 0xfff0;
constexpr USHORT KEY_HELD_BIT = 0x8000;
constexpr const wchar_t* WIN32_WINDOW_CLASS_NAME = L"pizzabox_window_class";
constexpr DWORD WIN32_WINDOW_STYLE = WS_OVERLAPPEDWINDOW;
constexpr DWORD WIN32_WINDOW_EX_STYLE = 0;

// The game's icon is icon resource 1 in its exe (resources/pizzabox.rc). Without one, Windows
// shows its default.
constexpr WORD WIN32_ICON_RESOURCE_ID = 1;

// Keys are read by scan code, which names the physical key whatever the layout. A key message
// carries it in lparam bits 16-23, and bit 24 marks the "extended" keys (E0 prefix) that share
// a code with another key: the arrows with the numpad, right Ctrl with left Ctrl, and so on.
// Scan codes here are written E0xx for extended keys.
constexpr uint32_t WIN32_SCAN_CODE_SHIFT = 16;
constexpr LPARAM WIN32_SCAN_CODE_MASK = 0xff;
constexpr LPARAM WIN32_EXTENDED_BIT = 1 << 24;
constexpr uint32_t WIN32_EXTENDED = 0xe000;
constexpr uint32_t WIN32_SCAN_CODE_COUNT = 256;
constexpr uint32_t WIN32_KEY_NAME_LENGTH = 64;
constexpr uint32_t WIN32_FIRST_HIGH_FUNCTION_KEY = 13;

// Typed text arrives as UTF-16 code units; characters past U+FFFF come as two (a surrogate pair).
constexpr uint32_t WIN32_HIGH_SURROGATE_FIRST = 0xd800;
constexpr uint32_t WIN32_HIGH_SURROGATE_LAST = 0xdbff;
constexpr uint32_t WIN32_LOW_SURROGATE_FIRST = 0xdc00;
constexpr uint32_t WIN32_LOW_SURROGATE_LAST = 0xdfff;
constexpr uint32_t WIN32_SURROGATE_BITS = 10;
constexpr uint32_t WIN32_SUPPLEMENTARY_FIRST = 0x10000;

// Control characters (Backspace, Enter, Tab, Escape, Ctrl+letter) are keys, not text.
constexpr uint32_t WIN32_FIRST_PRINTABLE = 0x20;
constexpr uint32_t WIN32_DELETE_CHARACTER = 0x7f;
constexpr uint32_t WIN32_LAST_CONTROL = 0x9f;

// UTF-8 encoding.
constexpr uint32_t UTF8_ONE_BYTE_LAST = 0x7f;
constexpr uint32_t UTF8_TWO_BYTES_LAST = 0x7ff;
constexpr uint32_t UTF8_THREE_BYTES_LAST = 0xffff;
constexpr uint32_t UTF8_MAX_BYTES = 4;
constexpr uint32_t UTF8_CONTINUATION = 0x80;
constexpr uint32_t UTF8_CONTINUATION_BITS = 6;
constexpr uint32_t UTF8_CONTINUATION_MASK = 0x3f;
constexpr uint8_t UTF8_CONTINUATION_TOP_BITS = 0xc0;
constexpr uint32_t UTF8_TWO_BYTE_LEAD = 0xc0;
constexpr uint32_t UTF8_THREE_BYTE_LEAD = 0xe0;
constexpr uint32_t UTF8_FOUR_BYTE_LEAD = 0xf0;

struct Win32KeyMapping
{
    uint32_t scan_code;
    PlatformKey key;
};

constexpr Win32KeyMapping WIN32_KEY_MAPPINGS[] = {
    { 0x1e, PlatformKey::A }, { 0x30, PlatformKey::B }, { 0x2e, PlatformKey::C },
    { 0x20, PlatformKey::D }, { 0x12, PlatformKey::E }, { 0x21, PlatformKey::F },
    { 0x22, PlatformKey::G }, { 0x23, PlatformKey::H }, { 0x17, PlatformKey::I },
    { 0x24, PlatformKey::J }, { 0x25, PlatformKey::K }, { 0x26, PlatformKey::L },
    { 0x32, PlatformKey::M }, { 0x31, PlatformKey::N }, { 0x18, PlatformKey::O },
    { 0x19, PlatformKey::P }, { 0x10, PlatformKey::Q }, { 0x13, PlatformKey::R },
    { 0x1f, PlatformKey::S }, { 0x14, PlatformKey::T }, { 0x16, PlatformKey::U },
    { 0x2f, PlatformKey::V }, { 0x11, PlatformKey::W }, { 0x2d, PlatformKey::X },
    { 0x15, PlatformKey::Y }, { 0x2c, PlatformKey::Z },
    { 0x0b, PlatformKey::NUMBER_0 }, { 0x02, PlatformKey::NUMBER_1 },
    { 0x03, PlatformKey::NUMBER_2 }, { 0x04, PlatformKey::NUMBER_3 },
    { 0x05, PlatformKey::NUMBER_4 }, { 0x06, PlatformKey::NUMBER_5 },
    { 0x07, PlatformKey::NUMBER_6 }, { 0x08, PlatformKey::NUMBER_7 },
    { 0x09, PlatformKey::NUMBER_8 }, { 0x0a, PlatformKey::NUMBER_9 },
    { 0x39, PlatformKey::SPACE }, { 0x1c, PlatformKey::ENTER },
    { 0x01, PlatformKey::ESCAPE }, { 0x0f, PlatformKey::TAB },
    { 0x0e, PlatformKey::BACKSPACE },
    { 0xe04b, PlatformKey::LEFT }, { 0xe04d, PlatformKey::RIGHT },
    { 0xe048, PlatformKey::UP }, { 0xe050, PlatformKey::DOWN },
    { 0xe052, PlatformKey::INSERT }, { 0xe053, PlatformKey::DELETE_KEY },
    { 0xe047, PlatformKey::HOME }, { 0xe04f, PlatformKey::END },
    { 0xe049, PlatformKey::PAGE_UP }, { 0xe051, PlatformKey::PAGE_DOWN },
    { 0x29, PlatformKey::GRAVE }, { 0x0c, PlatformKey::MINUS },
    { 0x0d, PlatformKey::EQUALS }, { 0x1a, PlatformKey::LEFT_BRACKET },
    { 0x1b, PlatformKey::RIGHT_BRACKET }, { 0x2b, PlatformKey::BACKSLASH },
    { 0x27, PlatformKey::SEMICOLON }, { 0x28, PlatformKey::APOSTROPHE },
    { 0x33, PlatformKey::COMMA }, { 0x34, PlatformKey::PERIOD },
    { 0x35, PlatformKey::SLASH }, { 0x56, PlatformKey::INTERNATIONAL_BACKSLASH },
    { 0x3a, PlatformKey::CAPS_LOCK }, { 0x46, PlatformKey::SCROLL_LOCK },
    { 0xe045, PlatformKey::NUM_LOCK }, { 0xe037, PlatformKey::PRINT_SCREEN },
    { 0x45, PlatformKey::PAUSE }, { 0xe05d, PlatformKey::MENU },
    { 0x2a, PlatformKey::LEFT_SHIFT }, { 0x36, PlatformKey::RIGHT_SHIFT },
    { 0x1d, PlatformKey::LEFT_CONTROL }, { 0xe01d, PlatformKey::RIGHT_CONTROL },
    { 0x38, PlatformKey::LEFT_ALT }, { 0xe038, PlatformKey::RIGHT_ALT },
    { 0xe05b, PlatformKey::LEFT_SUPER }, { 0xe05c, PlatformKey::RIGHT_SUPER },
    { 0x3b, PlatformKey::F1 }, { 0x3c, PlatformKey::F2 }, { 0x3d, PlatformKey::F3 },
    { 0x3e, PlatformKey::F4 }, { 0x3f, PlatformKey::F5 }, { 0x40, PlatformKey::F6 },
    { 0x41, PlatformKey::F7 }, { 0x42, PlatformKey::F8 }, { 0x43, PlatformKey::F9 },
    { 0x44, PlatformKey::F10 }, { 0x57, PlatformKey::F11 }, { 0x58, PlatformKey::F12 },
    { 0x64, PlatformKey::F13 }, { 0x65, PlatformKey::F14 }, { 0x66, PlatformKey::F15 },
    { 0x67, PlatformKey::F16 }, { 0x68, PlatformKey::F17 }, { 0x69, PlatformKey::F18 },
    { 0x6a, PlatformKey::F19 }, { 0x6b, PlatformKey::F20 }, { 0x6c, PlatformKey::F21 },
    { 0x6d, PlatformKey::F22 }, { 0x6e, PlatformKey::F23 }, { 0x76, PlatformKey::F24 },
    { 0x52, PlatformKey::NUMPAD_0 }, { 0x4f, PlatformKey::NUMPAD_1 },
    { 0x50, PlatformKey::NUMPAD_2 }, { 0x51, PlatformKey::NUMPAD_3 },
    { 0x4b, PlatformKey::NUMPAD_4 }, { 0x4c, PlatformKey::NUMPAD_5 },
    { 0x4d, PlatformKey::NUMPAD_6 }, { 0x47, PlatformKey::NUMPAD_7 },
    { 0x48, PlatformKey::NUMPAD_8 }, { 0x49, PlatformKey::NUMPAD_9 },
    { 0x53, PlatformKey::NUMPAD_DECIMAL }, { 0xe035, PlatformKey::NUMPAD_DIVIDE },
    { 0x37, PlatformKey::NUMPAD_MULTIPLY }, { 0x4a, PlatformKey::NUMPAD_SUBTRACT },
    { 0x4e, PlatformKey::NUMPAD_ADD }, { 0xe01c, PlatformKey::NUMPAD_ENTER },
};

static_assert(sizeof(WIN32_KEY_MAPPINGS) / sizeof(WIN32_KEY_MAPPINGS[0]) == PLATFORM_KEY_COUNT,
              "every PlatformKey needs a scan code");

// platform_get_key_name looks a key's scan code up by its enum value.
constexpr bool win32_key_mappings_in_order()
{
    for (uint32_t index = 0; index < PLATFORM_KEY_COUNT; ++index)
    {
        if ((uint32_t)WIN32_KEY_MAPPINGS[index].key != index)
        {
            return false;
        }
    }
    return true;
}

static_assert(win32_key_mappings_in_order(), "WIN32_KEY_MAPPINGS must follow PlatformKey's order");

// The window procedure has no user pointer, so it reaches the one window's state here.
static PlatformState* window_platform;

// The first half of a surrogate pair, waiting for the second; 0 when none.
static uint32_t pending_high_surrogate;

// Set when this poll's text ran out of room; later characters of the same poll are dropped.
static bool text_full;

// The window's place and size in windowed mode, kept while it is fullscreen.
static WINDOWPLACEMENT windowed_placement;

// Whether this module has the cursor clipped (ClipCursor is system-wide, so it is undone exactly).
static bool cursor_clipped;

// Scan code -> PlatformKey index + 1, for plain and extended codes; 0 means no key (e.g. the fake
// Shift presses Windows sends around numpad keys with Num Lock on). Built at init.
static uint8_t scan_code_to_platform_key[WIN32_SCAN_CODE_COUNT];
static uint8_t extended_scan_code_to_platform_key[WIN32_SCAN_CODE_COUNT];

static LRESULT CALLBACK win32_window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
static void win32_set_key(WPARAM virtual_key, LPARAM lparam, bool down);
static uint8_t win32_find_key(WPARAM virtual_key, LPARAM lparam);
static bool win32_is_navigation_key(WPARAM virtual_key);
static void win32_add_text(WPARAM code_unit);
static void win32_update_cursor_clip();
static void win32_track_mouse(HWND hwnd);
static void win32_cover_monitor(HWND window);
static POINT win32_workspace_origin();
static bool win32_convert_title(const char* title, wchar_t* wide_title);
static void win32_fail_init(PlatformState* platform, HWND window);
static uint32_t win32_encode_utf8(uint32_t character, char* bytes);
static void win32_set_mouse_button(PlatformMouseButton button, bool down, HWND hwnd);
static bool win32_window_size_for_client(int32_t client_width, int32_t client_height, UINT dpi,
                                         SIZE* window_size);

bool platform_init(PlatformState* platform, const PlatformDescription& description)
{
    // Without this, Windows draws the game at 100% and stretches the window on scaled displays,
    // which blurs pixel art. Fails harmlessly if a manifest already set it.
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
    {
        log_info("DPI awareness was already set; leaving it");
    }

    for (const Win32KeyMapping& mapping : WIN32_KEY_MAPPINGS)
    {
        uint8_t* table = (mapping.scan_code & WIN32_EXTENDED) ? extended_scan_code_to_platform_key
                                                              : scan_code_to_platform_key;
        table[mapping.scan_code & WIN32_SCAN_CODE_MASK] = (uint8_t)((uint32_t)mapping.key + 1);
    }

    window_platform = platform;
    platform->input = {};
    platform->instance_handle = GetModuleHandleW(nullptr);
    platform->quit_requested = false;
    platform->focused = false;
    platform->text_input = false;
    platform->cursor_hidden = false;
    platform->cursor_confined = false;
    platform->window_mode = PlatformWindowMode::WINDOWED;
    pending_high_surrogate = 0;
    platform->width = description.width;
    platform->height = description.height;

    // Icons loaded with LR_SHARED belong to the system: never destroyed. The big one is picked
    // at the system's icon size, the small one (title bar) at the small icon size.
    HINSTANCE instance = (HINSTANCE)platform->instance_handle;
    const wchar_t* icon_name = MAKEINTRESOURCEW(WIN32_ICON_RESOURCE_ID);
    HICON big_icon = (HICON)LoadImageW(instance, icon_name, IMAGE_ICON,
                                       GetSystemMetrics(SM_CXICON),
                                       GetSystemMetrics(SM_CYICON), LR_SHARED);
    HICON small_icon = (HICON)LoadImageW(instance, icon_name, IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON),
                                         GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    if (!big_icon || !small_icon)
    {
        log_info("The exe has no icon resource %u; using Windows' default icon",
                 (uint32_t)WIN32_ICON_RESOURCE_ID);
    }

    WNDCLASSEXW window_class = {};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = win32_window_proc;
    window_class.hInstance = instance;
    window_class.hIcon = big_icon;
    window_class.hIconSm = small_icon;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = WIN32_WINDOW_CLASS_NAME;

    if (!RegisterClassExW(&window_class))
    {
        log_error("RegisterClassExW failed (%lu)", GetLastError());
        window_platform = nullptr;
        return false;
    }

    wchar_t title[WIN32_MAX_TITLE_LENGTH];
    if (!win32_convert_title(description.title, title))
    {
        log_error("Window title could not be converted to UTF-16");
        win32_fail_init(platform, nullptr);
        return false;
    }

    HWND window = CreateWindowExW(WIN32_WINDOW_EX_STYLE,
                                  WIN32_WINDOW_CLASS_NAME,
                                  title,
                                  WIN32_WINDOW_STYLE,
                                  CW_USEDEFAULT,
                                  CW_USEDEFAULT,
                                  description.width,
                                  description.height,
                                  nullptr,
                                  nullptr,
                                  (HINSTANCE)platform->instance_handle,
                                  nullptr);

    if (!window)
    {
        log_error("CreateWindowExW failed (%lu)", GetLastError());
        win32_fail_init(platform, nullptr);
        return false;
    }

    // Border sizes depend on the DPI of the monitor the window opened on, which is only known
    // now. Sizing with another monitor's DPI leaves the client area a few pixels short, and then
    // a fixed game size may no longer fit at the scale it was meant for.
    SIZE window_size = {};
    if (!win32_window_size_for_client(description.width, description.height,
                                      GetDpiForWindow(window), &window_size) ||
        !SetWindowPos(window, nullptr, 0, 0, window_size.cx, window_size.cy,
                      SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE))
    {
        log_warning("The window could not be sized; its client area may not be %dx%d",
                    description.width, description.height);
    }

    // Text input starts off, and with it the input tool for Japanese, Chinese and Korean.
    ImmAssociateContextEx(window, nullptr, 0);

    platform->window_handle = window;
    windowed_placement = {};
    windowed_placement.length = sizeof(windowed_placement);
    GetWindowPlacement(window, &windowed_placement);
    platform_set_window_mode(platform, description.window_mode);

    // Without SDL the game still runs, just without gamepads.
    gamepad_sdl_init();

    LARGE_INTEGER frequency = {};
    LARGE_INTEGER counter = {};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);

    platform->performance_frequency = frequency.QuadPart;
    platform->start_counter = counter.QuadPart;
    platform->last_counter = counter.QuadPart;

    log_info("Win32 platform initialized");
    return true;
}

void platform_show_window(PlatformState* platform)
{
    // ShowWindow returns whether the window was visible before, not success.
    ShowWindow((HWND)platform->window_handle, SW_SHOW);
}

void platform_poll_events(PlatformState* platform)
{
    MSG message = {};
    platform->input.mouse_wheel = 0.0f;
    platform->input.text[0] = 0;
    platform->input.text_length = 0;
    text_full = false;

    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
    {
        if (message.message == WM_QUIT)
        {
            platform->quit_requested = true;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    gamepad_sdl_update(&platform->input, platform->focused);
}

void platform_wait_for_events(PlatformState* platform)
{
    if (!WaitMessage())
    {
        log_warning("WaitMessage failed (%lu)", GetLastError());
    }

    platform_poll_events(platform);
}

void platform_set_text_input(PlatformState* platform, bool enabled)
{
    // IACE_DEFAULT gives the window its default input context back; no flags and no context
    // takes it away.
    HWND window = (HWND)platform->window_handle;
    if (!ImmAssociateContextEx(window, nullptr, enabled ? IACE_DEFAULT : 0))
    {
        log_warning("The system's input tool could not be turned %s", enabled ? "on" : "off");
    }

    platform->text_input = enabled;
    pending_high_surrogate = 0;
}

void platform_set_window_mode(PlatformState* platform, PlatformWindowMode mode)
{
    bool known = mode == PlatformWindowMode::WINDOWED ||
                 mode == PlatformWindowMode::BORDERLESS_FULLSCREEN ||
                 mode == PlatformWindowMode::EXCLUSIVE_FULLSCREEN;
    if (!known)
    {
        log_error("platform_set_window_mode: %u is not a window mode", (uint32_t)mode);
        return;
    }

    if (mode == platform->window_mode)
    {
        return;
    }

    HWND window = (HWND)platform->window_handle;
    if (platform->window_mode == PlatformWindowMode::WINDOWED)
    {
        windowed_placement.length = sizeof(windowed_placement);
        GetWindowPlacement(window, &windowed_placement);
    }
    platform->window_mode = mode;

    // Changing the style must not show a hidden window (before the first frame) or un-minimize
    // a minimized one.
    LONG_PTR kept = GetWindowLongPtrW(window, GWL_STYLE) & (WS_VISIBLE | WS_MINIMIZE);
    bool visible = (kept & WS_VISIBLE) != 0;
    bool minimized = IsIconic(window) != FALSE;
    switch (mode)
    {
        case PlatformWindowMode::WINDOWED:
        {
            SetWindowLongPtrW(window, GWL_STYLE, (LONG_PTR)WIN32_WINDOW_STYLE | kept);
            WINDOWPLACEMENT placement = windowed_placement;
            if (!visible)
            {
                placement.showCmd = SW_HIDE;
            }
            else if (minimized)
            {
                // Comes back maximized if it was maximized before going fullscreen.
                placement.showCmd = SW_SHOWMINNOACTIVE;
                if (windowed_placement.showCmd == SW_SHOWMAXIMIZED)
                {
                    placement.flags |= WPF_RESTORETOMAXIMIZED;
                }
            }
            else if (placement.showCmd != SW_SHOWMAXIMIZED)
            {
                placement.showCmd = SW_SHOWNORMAL;
            }
            SetWindowPlacement(window, &placement);
            SetWindowPos(window, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                             SWP_NOACTIVATE);
            return;
        }

        case PlatformWindowMode::BORDERLESS_FULLSCREEN:
        case PlatformWindowMode::EXCLUSIVE_FULLSCREEN:
            SetWindowLongPtrW(window, GWL_STYLE, (LONG_PTR)WS_POPUP | kept);
            win32_cover_monitor(window);
            return;
    }
}

bool platform_set_window_size(PlatformState* platform, int32_t width, int32_t height)
{
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    HWND window = (HWND)platform->window_handle;
    SIZE size = {};
    if (!win32_window_size_for_client(width, height, GetDpiForWindow(window), &size))
    {
        return false;
    }

    if (platform->window_mode != PlatformWindowMode::WINDOWED)
    {
        RECT* normal = &windowed_placement.rcNormalPosition;
        normal->right = normal->left + size.cx;
        normal->bottom = normal->top + size.cy;
        if (windowed_placement.showCmd == SW_SHOWMAXIMIZED)
        {
            windowed_placement.showCmd = SW_SHOWNORMAL;
        }
        return true;
    }

    // A minimized window gets its restored size changed, and stays minimized.
    if (IsIconic(window))
    {
        WINDOWPLACEMENT placement = {};
        placement.length = sizeof(placement);
        GetWindowPlacement(window, &placement);
        placement.rcNormalPosition.right = placement.rcNormalPosition.left + size.cx;
        placement.rcNormalPosition.bottom = placement.rcNormalPosition.top + size.cy;
        placement.showCmd = SW_SHOWMINNOACTIVE;
        placement.flags &= ~(UINT)WPF_RESTORETOMAXIMIZED;
        return SetWindowPlacement(window, &placement) != FALSE;
    }

    // A maximized window is restored first, or the new size would only apply after un-maximizing.
    if (IsZoomed(window))
    {
        ShowWindow(window, SW_RESTORE);
    }

    return SetWindowPos(window, nullptr, 0, 0, size.cx, size.cy,
                        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

void platform_set_cursor_visible(PlatformState* platform, bool visible)
{
    platform->cursor_hidden = !visible;

    // Windows sets the cursor again only when the mouse moves; do it now if it is over the window.
    if (platform->input.mouse_in_window)
    {
        SetCursor(visible ? LoadCursorW(nullptr, IDC_ARROW) : nullptr);
    }
}

void platform_set_cursor_confined(PlatformState* platform, bool confined)
{
    platform->cursor_confined = confined;
    win32_update_cursor_clip();
}

bool platform_is_key_down(const PlatformState& platform, PlatformKey key)
{
    return (uint32_t)key < PLATFORM_KEY_COUNT && platform.input.key_down[(uint32_t)key];
}

bool platform_get_key_name(PlatformKey key, char* name, uint32_t capacity)
{
    if (capacity == 0)
    {
        return false;
    }

    name[0] = 0;
    if ((uint32_t)key >= PLATFORM_KEY_COUNT)
    {
        return false;
    }

    uint32_t scan_code = WIN32_KEY_MAPPINGS[(uint32_t)key].scan_code;
    LPARAM lparam = (LPARAM)(scan_code & WIN32_SCAN_CODE_MASK) << WIN32_SCAN_CODE_SHIFT;
    if (scan_code & WIN32_EXTENDED)
    {
        lparam |= WIN32_EXTENDED_BIT;
    }

    // Most layouts have no names for F13-F24; they are named the way F1-F12 are.
    bool high_function_key = key >= PlatformKey::F13 && key <= PlatformKey::F24;
    if (high_function_key)
    {
        uint32_t offset = (uint32_t)key - (uint32_t)PlatformKey::F13;
        uint32_t number = WIN32_FIRST_HIGH_FUNCTION_KEY + offset;
        int written = snprintf(name, capacity, "F%u", number);
        return written > 0 && (uint32_t)written < capacity;
    }

    wchar_t wide_name[WIN32_KEY_NAME_LENGTH];
    if (GetKeyNameTextW((LONG)lparam, wide_name, WIN32_KEY_NAME_LENGTH) == 0)
    {
        return false;
    }

    if (WideCharToMultiByte(CP_UTF8, 0, wide_name, -1, name, (int)capacity, nullptr, nullptr) == 0)
    {
        name[0] = 0;
        return false;
    }

    return true;
}

bool platform_is_mouse_button_down(const PlatformState& platform, PlatformMouseButton button)
{
    return (uint32_t)button < PLATFORM_MOUSE_BUTTON_COUNT &&
           platform.input.mouse_button_down[(uint32_t)button];
}

bool platform_is_focused(const PlatformState& platform)
{
    return platform.focused;
}

bool platform_should_quit(const PlatformState& platform)
{
    return platform.quit_requested;
}

float platform_get_delta_seconds(PlatformState* platform)
{
    LARGE_INTEGER counter = {};
    QueryPerformanceCounter(&counter);

    int64_t elapsed = counter.QuadPart - platform->last_counter;
    platform->last_counter = counter.QuadPart;

    return (float)((double)elapsed / (double)platform->performance_frequency);
}

double platform_get_seconds(const PlatformState& platform)
{
    LARGE_INTEGER counter = {};
    QueryPerformanceCounter(&counter);

    int64_t elapsed = counter.QuadPart - platform.start_counter;
    return (double)elapsed / (double)platform.performance_frequency;
}

void platform_shutdown(PlatformState* platform)
{
    gamepad_sdl_shutdown();
    platform->cursor_confined = false;
    win32_update_cursor_clip();

    if (platform->window_handle)
    {
        DestroyWindow((HWND)platform->window_handle);
        platform->window_handle = nullptr;
    }

    if (!UnregisterClassW(WIN32_WINDOW_CLASS_NAME, (HINSTANCE)platform->instance_handle))
    {
        log_warning("UnregisterClassW failed (%lu)", GetLastError());
    }

    window_platform = nullptr;
}

static LRESULT CALLBACK win32_window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch (msg)
    {
        case WM_CLOSE:
        case WM_DESTROY:
            if (window_platform)
            {
                window_platform->quit_requested = true;
            }
            return 0;

        // Moving to a monitor with another DPI: the client area keeps its size in pixels (only
        // the borders change), so the game's scale doesn't change. Windows asks for the new
        // window size first, then passes it back as the suggested rect.
        case WM_GETDPISCALEDSIZE:
        {
            // Fullscreen windows are fitted to the monitor in WM_DPICHANGED instead.
            if (window_platform && window_platform->window_mode != PlatformWindowMode::WINDOWED)
            {
                return FALSE;
            }

            RECT client = {};
            GetClientRect(hwnd, &client);
            return win32_window_size_for_client(client.right, client.bottom, (UINT)wparam,
                                                (SIZE*)lparam);
        }

        case WM_DPICHANGED:
        {
            if (window_platform && window_platform->window_mode != PlatformWindowMode::WINDOWED)
            {
                win32_cover_monitor(hwnd);
                return 0;
            }

            const RECT* suggested = (const RECT*)lparam;
            if (!SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                              suggested->right - suggested->left,
                              suggested->bottom - suggested->top,
                              SWP_NOZORDER | SWP_NOACTIVATE))
            {
                log_warning("The window could not be resized for the new DPI (%lu)",
                            GetLastError());
            }
            return 0;
        }

        case WM_SIZE:
            if (window_platform)
            {
                window_platform->width = LOWORD(lparam);
                window_platform->height = HIWORD(lparam);
                win32_update_cursor_clip();
            }
            return 0;

        case WM_MOVE:
            win32_update_cursor_clip();
            return 0;

        // The monitor's resolution changed: a fullscreen window covers it again.
        case WM_DISPLAYCHANGE:
            if (window_platform && window_platform->window_mode != PlatformWindowMode::WINDOWED)
            {
                win32_cover_monitor(hwnd);
            }
            break;

        // Exclusive fullscreen gets out of the way when the player switches to another program.
        case WM_ACTIVATEAPP:
            if (window_platform && !wparam &&
                window_platform->window_mode == PlatformWindowMode::EXCLUSIVE_FULLSCREEN)
            {
                ShowWindow(hwnd, SW_MINIMIZE);
            }
            break;

        // Over the drawing area the cursor is the arrow or, if hidden, none; over the borders
        // Windows picks its resize arrows.
        case WM_SETCURSOR:
            if (window_platform && window_platform->cursor_hidden && LOWORD(lparam) == HTCLIENT)
            {
                SetCursor(nullptr);
                return TRUE;
            }
            break;

        case WM_MOUSELEAVE:
            if (window_platform)
            {
                window_platform->input.mouse_in_window = false;
            }
            return 0;

        // Alt and F10 arrive as system keys. They still go to DefWindowProc after, so
        // Alt+F4 keeps working.
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            win32_set_key(wparam, lparam, true);
            break;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            win32_set_key(wparam, lparam, false);
            break;

        // Alt, F10, Alt+Space and Alt+letter would open the window menu (a modal loop that stops
        // the game) or beep. Keyboard menu access is blocked; Alt+F4 is SC_CLOSE and still
        // works, as does the mouse.
        case WM_SYSCOMMAND:
            if ((wparam & SYSCOMMAND_MASK) == SC_KEYMENU)
            {
                return 0;
            }
            break;

        case WM_SETFOCUS:
            if (window_platform)
            {
                window_platform->focused = true;
                win32_update_cursor_clip();
            }
            break;

        // Keys released while another window has focus never send a key up, so everything held
        // is let go now. The mouse position stays: the mouse didn't move.
        case WM_KILLFOCUS:
            if (window_platform)
            {
                PlatformInput* input = &window_platform->input;
                window_platform->focused = false;
                win32_update_cursor_clip();
                for (bool& down : input->key_down)
                {
                    down = false;
                }
                for (bool& down : input->mouse_button_down)
                {
                    down = false;
                }
            }
            break;

        case WM_MOUSEMOVE:
            if (window_platform)
            {
                window_platform->input.mouse_x = GET_X_LPARAM(lparam);
                window_platform->input.mouse_y = GET_Y_LPARAM(lparam);
                win32_track_mouse(hwnd);
            }
            return 0;

        case WM_LBUTTONDOWN:
            win32_set_mouse_button(PlatformMouseButton::LEFT, true, hwnd);
            return 0;

        case WM_LBUTTONUP:
            win32_set_mouse_button(PlatformMouseButton::LEFT, false, hwnd);
            return 0;

        case WM_RBUTTONDOWN:
            win32_set_mouse_button(PlatformMouseButton::RIGHT, true, hwnd);
            return 0;

        case WM_RBUTTONUP:
            win32_set_mouse_button(PlatformMouseButton::RIGHT, false, hwnd);
            return 0;

        case WM_MBUTTONDOWN:
            win32_set_mouse_button(PlatformMouseButton::MIDDLE, true, hwnd);
            return 0;

        case WM_MBUTTONUP:
            win32_set_mouse_button(PlatformMouseButton::MIDDLE, false, hwnd);
            return 0;

        case WM_CHAR:
            win32_add_text(wparam);
            return 0;

        // Side buttons: the message must return TRUE.
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
        {
            PlatformMouseButton button = GET_XBUTTON_WPARAM(wparam) == XBUTTON1
                                             ? PlatformMouseButton::BACK
                                             : PlatformMouseButton::FORWARD;
            win32_set_mouse_button(button, msg == WM_XBUTTONDOWN, hwnd);
            return TRUE;
        }

        case WM_MOUSEWHEEL:
            if (window_platform)
            {
                short delta = GET_WHEEL_DELTA_WPARAM(wparam);
                window_platform->input.mouse_wheel += (float)delta / (float)WHEEL_DELTA;
            }
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static void win32_set_key(WPARAM virtual_key, LPARAM lparam, bool down)
{
    if (!window_platform)
    {
        return;
    }

    uint8_t mapped = win32_find_key(virtual_key, lparam);
    if (mapped == 0)
    {
        return;
    }

    PlatformKey key = (PlatformKey)(mapped - 1);
    window_platform->input.key_down[mapped - 1] = down;

    // With both Shift keys held, Windows sends only one key up when they are let go, so one would
    // stay down. On any Shift key up, each Shift is down only if Windows still says so.
    bool shift = key == PlatformKey::LEFT_SHIFT || key == PlatformKey::RIGHT_SHIFT;
    if (shift && !down)
    {
        bool* key_down = window_platform->input.key_down;
        key_down[(uint32_t)PlatformKey::LEFT_SHIFT] =
            ((USHORT)GetKeyState(VK_LSHIFT) & KEY_HELD_BIT) != 0;
        key_down[(uint32_t)PlatformKey::RIGHT_SHIFT] =
            ((USHORT)GetKeyState(VK_RSHIFT) & KEY_HELD_BIT) != 0;
    }
}

// Returns the PlatformKey index + 1 for a key message, or 0 if it isn't a key we report.
static uint8_t win32_find_key(WPARAM virtual_key, LPARAM lparam)
{
    // Pause and Num Lock share a scan code; their virtual keys tell them apart. Ctrl+Pause
    // arrives as VK_CANCEL.
    switch (virtual_key)
    {
        case VK_PAUSE:
        case VK_CANCEL:
            return (uint8_t)((uint32_t)PlatformKey::PAUSE + 1);

        case VK_NUMLOCK:
            return (uint8_t)((uint32_t)PlatformKey::NUM_LOCK + 1);

        case VK_SNAPSHOT:
            return (uint8_t)((uint32_t)PlatformKey::PRINT_SCREEN + 1);
    }

    uint32_t scan_code = (uint32_t)((lparam >> WIN32_SCAN_CODE_SHIFT) & WIN32_SCAN_CODE_MASK);
    bool extended = (lparam & WIN32_EXTENDED_BIT) != 0;

    // Input made up by a program (SendInput, posted messages) may have no scan code.
    if (scan_code == 0)
    {
        UINT mapped = MapVirtualKeyW((UINT)virtual_key, MAPVK_VK_TO_VSC_EX);
        scan_code = mapped & WIN32_SCAN_CODE_MASK;
        extended = (mapped & WIN32_EXTENDED) == WIN32_EXTENDED ||
                   win32_is_navigation_key(virtual_key);
    }

    return extended ? extended_scan_code_to_platform_key[scan_code]
                    : scan_code_to_platform_key[scan_code];
}

// Clips the cursor to the window's drawing area while confined, focused and not minimized, and
// lets it go otherwise. Called whenever any of those or the window's place changes.
static void win32_update_cursor_clip()
{
    PlatformState* platform = window_platform;
    bool clip = platform && platform->cursor_confined && platform->focused &&
                platform->width > 0 && platform->height > 0;
    if (!clip)
    {
        if (cursor_clipped && !ClipCursor(nullptr))
        {
            log_warning("The cursor could not be released (%lu)", GetLastError());
        }
        cursor_clipped = false;
        return;
    }

    HWND window = (HWND)platform->window_handle;
    RECT area = {};
    GetClientRect(window, &area);
    POINT top_left = { area.left, area.top };
    POINT bottom_right = { area.right, area.bottom };
    ClientToScreen(window, &top_left);
    ClientToScreen(window, &bottom_right);
    RECT screen_area = { top_left.x, top_left.y, bottom_right.x, bottom_right.y };
    if (!ClipCursor(&screen_area))
    {
        log_warning("The cursor could not be kept in the window (%lu)", GetLastError());
        return;
    }
    cursor_clipped = true;
}

// Places the window over the whole monitor it is on. A minimized window sits far off screen, so
// its monitor is the one its restored place is on, and it is placed there for when it comes back.
static void win32_cover_monitor(HWND window)
{
    WINDOWPLACEMENT placement = {};
    placement.length = sizeof(placement);
    GetWindowPlacement(window, &placement);
    bool minimized = IsIconic(window) != FALSE;

    // The restored place is in workspace coordinates: screen coordinates moved by where the
    // main monitor's work area starts (a taskbar on the top or left shifts them).
    POINT workspace = win32_workspace_origin();
    RECT restored_on_screen = placement.rcNormalPosition;
    OffsetRect(&restored_on_screen, workspace.x, workspace.y);
    HMONITOR monitor_handle = minimized
                                  ? MonitorFromRect(&restored_on_screen, MONITOR_DEFAULTTONEAREST)
                                  : MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(monitor_handle, &monitor))
    {
        log_warning("The window's monitor could not be found; fullscreen may not cover it");
        return;
    }

    if (minimized)
    {
        RECT area = monitor.rcMonitor;
        OffsetRect(&area, -workspace.x, -workspace.y);
        placement.rcNormalPosition = area;
        placement.flags &= ~(UINT)WPF_RESTORETOMAXIMIZED;
        placement.showCmd = SW_SHOWMINNOACTIVE;
        SetWindowPlacement(window, &placement);
        SetWindowPos(window, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    RECT area = monitor.rcMonitor;
    if (!SetWindowPos(window, HWND_TOP, area.left, area.top, area.right - area.left,
                      area.bottom - area.top, SWP_FRAMECHANGED | SWP_NOACTIVATE))
    {
        log_warning("The window could not cover its monitor (%lu)", GetLastError());
    }
}

// Where workspace coordinates (a window's restored place) start on screen: the top-left of the
// main monitor's work area.
static POINT win32_workspace_origin()
{
    POINT origin = {};
    MONITORINFO primary = {};
    primary.cbSize = sizeof(primary);
    POINT screen_origin = {};
    if (GetMonitorInfoW(MonitorFromPoint(screen_origin, MONITOR_DEFAULTTOPRIMARY), &primary))
    {
        origin.x = primary.rcWork.left;
        origin.y = primary.rcWork.top;
    }
    return origin;
}

// The first move over the window marks the mouse as inside and asks Windows for a WM_MOUSELEAVE.
static void win32_track_mouse(HWND hwnd)
{
    if (window_platform->input.mouse_in_window)
    {
        return;
    }

    TRACKMOUSEEVENT track = {};
    track.cbSize = sizeof(track);
    track.dwFlags = TME_LEAVE;
    track.hwndTrack = hwnd;
    if (!TrackMouseEvent(&track))
    {
        log_warning("TrackMouseEvent failed (%lu)", GetLastError());
        return;
    }
    window_platform->input.mouse_in_window = true;
}

// Adds one UTF-16 code unit of typed text to the poll's text, as UTF-8.
static void win32_add_text(WPARAM code_unit)
{
    if (!window_platform || !window_platform->text_input)
    {
        return;
    }

    uint32_t unit = (uint32_t)code_unit;
    if (unit >= WIN32_HIGH_SURROGATE_FIRST && unit <= WIN32_HIGH_SURROGATE_LAST)
    {
        pending_high_surrogate = unit;
        return;
    }

    uint32_t character = unit;
    if (unit >= WIN32_LOW_SURROGATE_FIRST && unit <= WIN32_LOW_SURROGATE_LAST)
    {
        if (pending_high_surrogate == 0)
        {
            return;
        }

        uint32_t high = pending_high_surrogate - WIN32_HIGH_SURROGATE_FIRST;
        uint32_t low = unit - WIN32_LOW_SURROGATE_FIRST;
        character = WIN32_SUPPLEMENTARY_FIRST + (high << WIN32_SURROGATE_BITS) + low;
    }
    pending_high_surrogate = 0;

    bool control = character < WIN32_FIRST_PRINTABLE ||
                   (character >= WIN32_DELETE_CHARACTER && character <= WIN32_LAST_CONTROL);
    if (control)
    {
        return;
    }

    // Once a character doesn't fit, the rest of this poll's text is dropped too, so the text is
    // cut cleanly instead of losing a character from the middle.
    PlatformInput* input = &window_platform->input;
    char bytes[UTF8_MAX_BYTES];
    uint32_t count = win32_encode_utf8(character, bytes);
    if (text_full || input->text_length + count >= PLATFORM_TEXT_CAPACITY)
    {
        text_full = true;
        return;
    }

    for (uint32_t index = 0; index < count; ++index)
    {
        input->text[input->text_length + index] = bytes[index];
    }
    input->text_length += count;
    input->text[input->text_length] = 0;
}

// Writes character as 1 to 4 UTF-8 bytes and returns how many.
static uint32_t win32_encode_utf8(uint32_t character, char* bytes)
{
    if (character <= UTF8_ONE_BYTE_LAST)
    {
        bytes[0] = (char)character;
        return 1;
    }

    uint32_t count = 4;
    uint32_t lead = UTF8_FOUR_BYTE_LEAD;
    if (character <= UTF8_TWO_BYTES_LAST)
    {
        count = 2;
        lead = UTF8_TWO_BYTE_LEAD;
    }
    else if (character <= UTF8_THREE_BYTES_LAST)
    {
        count = 3;
        lead = UTF8_THREE_BYTE_LEAD;
    }

    for (uint32_t index = count - 1; index > 0; --index)
    {
        bytes[index] = (char)(UTF8_CONTINUATION | (character & UTF8_CONTINUATION_MASK));
        character >>= UTF8_CONTINUATION_BITS;
    }
    bytes[0] = (char)(lead | character);
    return count;
}

// The arrows and the block above them share scan codes with the numpad. MapVirtualKey gives these
// the numpad's code without the extended flag, so it is added here.
static bool win32_is_navigation_key(WPARAM virtual_key)
{
    switch (virtual_key)
    {
        case VK_INSERT:
        case VK_DELETE:
        case VK_HOME:
        case VK_END:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_LEFT:
        case VK_RIGHT:
        case VK_UP:
        case VK_DOWN:
            return true;
    }

    return false;
}

// Holding a button captures the mouse, so a drag that leaves the window still gets its release.
static void win32_set_mouse_button(PlatformMouseButton button, bool down, HWND hwnd)
{
    if (!window_platform)
    {
        return;
    }

    PlatformInput* input = &window_platform->input;
    input->mouse_button_down[(uint32_t)button] = down;

    if (down)
    {
        SetCapture(hwnd);
        return;
    }

    bool any_down = false;
    for (bool button_down : input->mouse_button_down)
    {
        any_down = any_down || button_down;
    }

    if (!any_down)
    {
        ReleaseCapture();
    }
}

// The outer window size whose client area is client_width x client_height at dpi.
static bool win32_window_size_for_client(int32_t client_width, int32_t client_height, UINT dpi,
                                         SIZE* window_size)
{
    RECT rect = {};
    rect.right = client_width;
    rect.bottom = client_height;
    if (!AdjustWindowRectExForDpi(&rect, WIN32_WINDOW_STYLE, FALSE, WIN32_WINDOW_EX_STYLE, dpi))
    {
        log_warning("AdjustWindowRectExForDpi failed (%lu)", GetLastError());
        return false;
    }

    window_size->cx = rect.right - rect.left;
    window_size->cy = rect.bottom - rect.top;
    return true;
}

// Converts the UTF-8 title to UTF-16, cut at a whole character if it is longer than the window
// title buffer. A null title is empty; bytes that aren't UTF-8 show as replacement characters.
// Returns false only if the conversion itself fails.
static bool win32_convert_title(const char* title, wchar_t* wide_title)
{
    wide_title[0] = 0;
    if (!title)
    {
        return true;
    }

    // Too long: cut to one byte under the buffer, moving back so a character isn't split (a
    // continuation byte at the cut means the cut is inside a character). A UTF-8 byte never
    // makes more than one UTF-16 unit, so the rest fits.
    size_t length = strnlen(title, WIN32_MAX_TITLE_LENGTH);
    if (length == WIN32_MAX_TITLE_LENGTH)
    {
        length = WIN32_MAX_TITLE_LENGTH - 1;
        while (length > 0 &&
               ((uint8_t)title[length] & UTF8_CONTINUATION_TOP_BITS) == UTF8_CONTINUATION)
        {
            length -= 1;
        }
    }

    if (length == 0)
    {
        return true;
    }

    int converted = MultiByteToWideChar(CP_UTF8, 0, title, (int)length, wide_title,
                                        WIN32_MAX_TITLE_LENGTH - 1);
    if (converted == 0)
    {
        return false;
    }

    wide_title[converted] = 0;
    return true;
}

// Undoes what platform_init did before it failed, so it can be called again.
static void win32_fail_init(PlatformState* platform, HWND window)
{
    if (window)
    {
        DestroyWindow(window);
    }

    UnregisterClassW(WIN32_WINDOW_CLASS_NAME, (HINSTANCE)platform->instance_handle);
    platform->window_handle = nullptr;
    window_platform = nullptr;
}
