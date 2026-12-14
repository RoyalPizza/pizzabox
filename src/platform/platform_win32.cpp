#include "platform/platform.hpp"

#include "core/log.hpp"

#include <windows.h>

#include <stdint.h>

constexpr int WIN32_MAX_TITLE_LENGTH = 256;
constexpr const wchar_t* WIN32_WINDOW_CLASS_NAME = L"pizzabox_window_class";

// The window procedure has no user pointer, so it reaches the one window's state here.
static PlatformState* window_platform;

static LRESULT CALLBACK win32_window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

bool platform_init(PlatformState* platform, const PlatformDescription& description)
{
    window_platform = platform;
    platform->instance_handle = GetModuleHandleW(nullptr);
    platform->quit_requested = false;
    platform->width = description.width;
    platform->height = description.height;

    WNDCLASSW window_class = {};
    window_class.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    window_class.lpfnWndProc = win32_window_proc;
    window_class.hInstance = (HINSTANCE)platform->instance_handle;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = WIN32_WINDOW_CLASS_NAME;

    if (!RegisterClassW(&window_class))
    {
        log_error("RegisterClassW failed");
        return false;
    }

    RECT window_rect = {};
    window_rect.right = description.width;
    window_rect.bottom = description.height;
    if (!AdjustWindowRect(&window_rect, WS_OVERLAPPEDWINDOW, FALSE))
    {
        log_warning("AdjustWindowRect failed; window size includes the borders");
    }

    wchar_t title[WIN32_MAX_TITLE_LENGTH];
    int converted = MultiByteToWideChar(CP_UTF8, 0, description.title, -1,
                                        title, WIN32_MAX_TITLE_LENGTH);
    if (converted == 0)
    {
        log_error("Window title could not be converted to UTF-16");
        return false;
    }

    HWND window = CreateWindowExW(0,
                                  WIN32_WINDOW_CLASS_NAME,
                                  title,
                                  WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT,
                                  CW_USEDEFAULT,
                                  window_rect.right - window_rect.left,
                                  window_rect.bottom - window_rect.top,
                                  nullptr,
                                  nullptr,
                                  (HINSTANCE)platform->instance_handle,
                                  nullptr);

    if (!window)
    {
        log_error("CreateWindowExW failed");
        return false;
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

        case WM_SIZE:
            if (window_platform)
            {
                window_platform->width = LOWORD(lparam);
                window_platform->height = HIWORD(lparam);
            }
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}
