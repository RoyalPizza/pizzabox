#include "platform/platform.hpp"

#include "core/log.hpp"

#include <windows.h>
#include <windowsx.h>

#include <stdint.h>

constexpr int WIN32_MAX_TITLE_LENGTH = 256;
constexpr uint32_t WIN32_VIRTUAL_KEY_COUNT = 256;

// The low 4 bits of a WM_SYSCOMMAND wparam are used by Windows itself.
constexpr WPARAM SYSCOMMAND_MASK = 0xfff0;
constexpr USHORT KEY_HELD_BIT = 0x8000;
constexpr const wchar_t* WIN32_WINDOW_CLASS_NAME = L"pizzabox_window_class";
constexpr DWORD WIN32_WINDOW_STYLE = WS_OVERLAPPEDWINDOW;
constexpr DWORD WIN32_WINDOW_EX_STYLE = 0;

struct Win32KeyMapping
{
    WPARAM virtual_key;
    PlatformKey key;
};

// Win32 virtual keys for the keys the platform reports. Letters and digits are their ASCII codes.
constexpr Win32KeyMapping WIN32_KEY_MAPPINGS[] = {
    { 'A', PlatformKey::A }, { 'B', PlatformKey::B }, { 'C', PlatformKey::C },
    { 'D', PlatformKey::D }, { 'E', PlatformKey::E }, { 'F', PlatformKey::F },
    { 'G', PlatformKey::G }, { 'H', PlatformKey::H }, { 'I', PlatformKey::I },
    { 'J', PlatformKey::J }, { 'K', PlatformKey::K }, { 'L', PlatformKey::L },
    { 'M', PlatformKey::M }, { 'N', PlatformKey::N }, { 'O', PlatformKey::O },
    { 'P', PlatformKey::P }, { 'Q', PlatformKey::Q }, { 'R', PlatformKey::R },
    { 'S', PlatformKey::S }, { 'T', PlatformKey::T }, { 'U', PlatformKey::U },
    { 'V', PlatformKey::V }, { 'W', PlatformKey::W }, { 'X', PlatformKey::X },
    { 'Y', PlatformKey::Y }, { 'Z', PlatformKey::Z },
    { '0', PlatformKey::NUMBER_0 }, { '1', PlatformKey::NUMBER_1 },
    { '2', PlatformKey::NUMBER_2 }, { '3', PlatformKey::NUMBER_3 },
    { '4', PlatformKey::NUMBER_4 }, { '5', PlatformKey::NUMBER_5 },
    { '6', PlatformKey::NUMBER_6 }, { '7', PlatformKey::NUMBER_7 },
    { '8', PlatformKey::NUMBER_8 }, { '9', PlatformKey::NUMBER_9 },
    { VK_SPACE, PlatformKey::SPACE }, { VK_RETURN, PlatformKey::ENTER },
    { VK_ESCAPE, PlatformKey::ESCAPE }, { VK_TAB, PlatformKey::TAB },
    { VK_BACK, PlatformKey::BACKSPACE },
    { VK_LEFT, PlatformKey::LEFT }, { VK_RIGHT, PlatformKey::RIGHT },
    { VK_UP, PlatformKey::UP }, { VK_DOWN, PlatformKey::DOWN },
    { VK_SHIFT, PlatformKey::SHIFT }, { VK_CONTROL, PlatformKey::CONTROL },
    { VK_MENU, PlatformKey::ALT },
    { VK_F1, PlatformKey::F1 }, { VK_F2, PlatformKey::F2 }, { VK_F3, PlatformKey::F3 },
    { VK_F4, PlatformKey::F4 }, { VK_F5, PlatformKey::F5 }, { VK_F6, PlatformKey::F6 },
    { VK_F7, PlatformKey::F7 }, { VK_F8, PlatformKey::F8 }, { VK_F9, PlatformKey::F9 },
    { VK_F10, PlatformKey::F10 }, { VK_F11, PlatformKey::F11 }, { VK_F12, PlatformKey::F12 },
};

static_assert(sizeof(WIN32_KEY_MAPPINGS) / sizeof(WIN32_KEY_MAPPINGS[0]) == PLATFORM_KEY_COUNT,
              "every PlatformKey needs a Win32 mapping");

// The window procedure has no user pointer, so it reaches the one window's state here.
static PlatformState* window_platform;

// Virtual key -> PlatformKey index + 1; 0 means the key isn't reported. Built at init.
static uint8_t virtual_key_to_platform_key[WIN32_VIRTUAL_KEY_COUNT];

static LRESULT CALLBACK win32_window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
static void win32_set_key(WPARAM virtual_key, bool down);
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

    for (uint32_t index = 0; index < PLATFORM_KEY_COUNT; ++index)
    {
        WPARAM virtual_key = WIN32_KEY_MAPPINGS[index].virtual_key;
        virtual_key_to_platform_key[virtual_key] = (uint8_t)WIN32_KEY_MAPPINGS[index].key + 1;
    }

    window_platform = platform;
    platform->instance_handle = GetModuleHandleW(nullptr);
    platform->quit_requested = false;
    platform->focused = false;
    platform->width = description.width;
    platform->height = description.height;

    WNDCLASSW window_class = {};
    window_class.lpfnWndProc = win32_window_proc;
    window_class.hInstance = (HINSTANCE)platform->instance_handle;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = WIN32_WINDOW_CLASS_NAME;

    if (!RegisterClassW(&window_class))
    {
        log_error("RegisterClassW failed");
        return false;
    }

    wchar_t title[WIN32_MAX_TITLE_LENGTH];
    int converted = MultiByteToWideChar(CP_UTF8, 0, description.title, -1,
                                        title, WIN32_MAX_TITLE_LENGTH);
    if (converted == 0)
    {
        log_error("Window title could not be converted to UTF-16");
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
        log_error("CreateWindowExW failed");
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

    LARGE_INTEGER frequency = {};
    LARGE_INTEGER counter = {};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);

    platform->window_handle = window;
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

    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
    {
        if (message.message == WM_QUIT)
        {
            platform->quit_requested = true;
        }

        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void platform_wait_for_events(PlatformState* platform)
{
    if (!WaitMessage())
    {
        log_warning("WaitMessage failed (%lu)", GetLastError());
    }

    platform_poll_events(platform);
}

bool platform_is_key_down(const PlatformState& platform, PlatformKey key)
{
    return platform.input.key_down[(uint32_t)key];
}

bool platform_is_mouse_button_down(const PlatformState& platform, PlatformMouseButton button)
{
    return platform.input.mouse_button_down[(uint32_t)button];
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
            RECT client = {};
            GetClientRect(hwnd, &client);
            return win32_window_size_for_client(client.right, client.bottom, (UINT)wparam,
                                                (SIZE*)lparam);
        }

        case WM_DPICHANGED:
        {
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
            }
            return 0;

        // Alt and F10 arrive as system keys. They still go to DefWindowProc after, so
        // Alt+F4 keeps working.
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            win32_set_key(wparam, true);
            break;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            win32_set_key(wparam, false);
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
            }
            break;

        // Keys released while another window has focus never send a key up, so everything held
        // is let go now. The mouse position stays: the mouse didn't move.
        case WM_KILLFOCUS:
            if (window_platform)
            {
                PlatformInput* input = &window_platform->input;
                window_platform->focused = false;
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

static void win32_set_key(WPARAM virtual_key, bool down)
{
    if (!window_platform || virtual_key >= WIN32_VIRTUAL_KEY_COUNT)
    {
        return;
    }

    uint8_t mapped = virtual_key_to_platform_key[virtual_key];
    if (mapped == 0)
    {
        return;
    }

    // Shift, Ctrl and Alt have a left and a right key behind one virtual key. Asking Windows
    // for the combined state keeps the key down while either side is held.
    bool modifier = virtual_key == VK_SHIFT || virtual_key == VK_CONTROL || virtual_key == VK_MENU;
    if (modifier)
    {
        down = ((USHORT)GetKeyState((int)virtual_key) & KEY_HELD_BIT) != 0;
    }

    window_platform->input.key_down[mapped - 1] = down;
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
