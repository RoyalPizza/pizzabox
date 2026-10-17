#include "platform.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../core/log.h"

static Platform_State* g_platform;

static LRESULT CALLBACK Win32_WindowProc(HWND window, UINT message, WPARAM w_param, LPARAM l_param)
{
    LRESULT result = 0;

    switch (message)
    {
        case WM_CLOSE:
        case WM_DESTROY:
        {
            if (g_platform)
            {
                g_platform->quit_requested = true;
            }
        } break;

        case WM_SIZE:
        {
            if (g_platform)
            {
                g_platform->width = LOWORD(l_param);
                g_platform->height = HIWORD(l_param);
            }
        } break;

        default:
        {
            result = DefWindowProcA(window, message, w_param, l_param);
        } break;
    }

    return result;
}

static bool Win32_Init(Platform_State* platform, const Platform_Desc* desc)
{
    g_platform = platform;
    platform->instance_handle = GetModuleHandleA(0);
    platform->quit_requested = false;
    platform->width = desc->width;
    platform->height = desc->height;

    WNDCLASSA window_class = {};
    window_class.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    window_class.lpfnWndProc = Win32_WindowProc;
    window_class.hInstance = (HINSTANCE)platform->instance_handle;
    window_class.hCursor = LoadCursorA(0, IDC_ARROW);
    window_class.lpszClassName = "pizzabox_window_class";

    if (!RegisterClassA(&window_class))
    {
        LOG_ERROR("RegisterClassA failed");
        return false;
    }

    RECT window_rect = {};
    window_rect.right = desc->width;
    window_rect.bottom = desc->height;
    AdjustWindowRect(&window_rect, WS_OVERLAPPEDWINDOW, FALSE);

    HWND window = CreateWindowExA(
        0,
        window_class.lpszClassName,
        desc->title,
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        window_rect.right - window_rect.left,
        window_rect.bottom - window_rect.top,
        0,
        0,
        (HINSTANCE)platform->instance_handle,
        0);

    if (!window)
    {
        LOG_ERROR("CreateWindowExA failed");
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

    LOG_INFO("Win32 platform initialized");
    return true;
}

static void Win32_PollEvents(Platform_State* platform)
{
    MSG message = {};
    while (PeekMessageA(&message, 0, 0, 0, PM_REMOVE))
    {
        if (message.message == WM_QUIT)
        {
            platform->quit_requested = true;
        }

        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
}

static bool Win32_ShouldQuit(Platform_State* platform)
{
    return platform->quit_requested;
}

static f32 Win32_GetDeltaSeconds(Platform_State* platform)
{
    LARGE_INTEGER counter = {};
    QueryPerformanceCounter(&counter);

    i64 elapsed = counter.QuadPart - platform->last_counter;
    platform->last_counter = counter.QuadPart;

    return (f32)((f64)elapsed / (f64)platform->performance_frequency);
}

static f64 Win32_GetSeconds(Platform_State* platform)
{
    LARGE_INTEGER counter = {};
    QueryPerformanceCounter(&counter);

    i64 elapsed = counter.QuadPart - platform->start_counter;
    return (f64)elapsed / (f64)platform->performance_frequency;
}

static void Win32_Shutdown(Platform_State* platform)
{
    if (platform->window_handle)
    {
        DestroyWindow((HWND)platform->window_handle);
        platform->window_handle = 0;
    }

    g_platform = 0;
}

Platform_Api Platform_GetWin32Api(void)
{
    Platform_Api api = {};
    api.init = Win32_Init;
    api.poll_events = Win32_PollEvents;
    api.should_quit = Win32_ShouldQuit;
    api.get_delta_seconds = Win32_GetDeltaSeconds;
    api.get_seconds = Win32_GetSeconds;
    api.shutdown = Win32_Shutdown;
    return api;
}
