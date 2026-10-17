// main.cpp (minimal complete example)
// Project settings (as requested):
//   Linker → System → SubSystem = WINDOWS (/SUBSYSTEM:WINDOWS)
//   Linker → Advanced → Entry Point = mainCRTStartup
//   Link libraries: d3d11.lib d3dcompiler.lib dxgi.lib
//   Shader files default.vs + default.ps must be next to the .exe

#define UNICODE
#define _UNICODE

#include "renderer.h"
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

// Simple programmatic texture creator (solid color)
// Replace this with a real BMP/DDS loader (WIC or manual GDI) in your project.
// Example usage: CreateSolidColorTexture(device, 64, 64, 0xFFFF0000) = opaque red
ID3D11ShaderResourceView* CreateSolidColorTexture(ID3D11Device* device, UINT w, UINT h, UINT rgba)
{
    UINT* pixels = (UINT*)malloc(w * h * 4);
    for (UINT i = 0; i < w * h; ++i) pixels[i] = rgba;  // 0xAARRGGBB

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = pixels;
    sd.SysMemPitch = w * 4;

    ID3D11Texture2D* tex = NULL;
    device->CreateTexture2D(&td, &sd, &tex);

    ID3D11ShaderResourceView* srv = NULL;
    device->CreateShaderResourceView(tex, NULL, &srv);

    tex->Release();
    free(pixels);
    return srv;
}

// Win32 window procedure
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

int main()
{
    // 
    WNDCLASS wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = L"MinimalDX11";
    RegisterClass(&wc);

    HWND hwnd = CreateWindow(L"MinimalDX11", L"Minimal DX11 2D Renderer",
                             WS_OVERLAPPEDWINDOW, 100, 100, 800, 600,
                             NULL, NULL, wc.hInstance, NULL);
    ShowWindow(hwnd, SW_SHOW);

    // DX11
    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount = 1;
    scd.BufferDesc.Width = 800;
    scd.BufferDesc.Height = 600;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;

    ID3D11Device* device = NULL;
    ID3D11DeviceContext* context = NULL;
    IDXGISwapChain* swapChain = NULL;
    D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
                                  NULL, 0, D3D11_SDK_VERSION,
                                  &scd, &swapChain, &device, NULL, &context);

    // RTV
    ID3D11Texture2D* backBuffer = NULL;
    swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&backBuffer);
    ID3D11RenderTargetView* rtv = NULL;
    device->CreateRenderTargetView(backBuffer, NULL, &rtv);
    backBuffer->Release();

    // === RENDERER INIT ===
    Renderer renderer = {};
    initRenderer(&renderer, device, context, rtv, 800, 600);

    // === EXAMPLE TEXTURES (programmatic - replace with real file loader) ===
    ID3D11ShaderResourceView* bgTex = CreateSolidColorTexture(device, 64, 64, 0xFF222222); // dark gray
    ID3D11ShaderResourceView* spriteTex = CreateSolidColorTexture(device, 64, 64, 0xFFFF8800); // orange

    // === MAIN LOOP ===
    MSG msg = {};
    while (true)
    {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT) break;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            continue;
        }

        // Render
        context->OMSetRenderTargets(1, &rtv, NULL);  // set RTV every frame

        beginFrame(&renderer);
        clear(&renderer, 0.05f, 0.05f, 0.1f, 1.0f);

        // Background (full-screen quad)
        drawSprite(&renderer, bgTex, 0.0f, 0.0f, 800.0f, 600.0f);

        // Sprites
        drawSprite(&renderer, spriteTex, 100.0f, 100.0f, 128.0f, 128.0f, 0,0,1,1, 1,1,1,1);
        drawSprite(&renderer, spriteTex, 300.0f, 200.0f, 64.0f, 64.0f, 0,0,1,1, 0.5f,1,0.5f,1);
        drawSprite(&renderer, spriteTex, 500.0f, 300.0f, 200.0f, 80.0f);

        endFrame(&renderer);

        swapChain->Present(1, 0);   // vsync
    }

    // Cleanup
    bgTex->Release();
    spriteTex->Release();
    rtv->Release();
    shutdownRenderer(&renderer);
    swapChain->Release();
    context->Release();
    device->Release();

    return 0;
}