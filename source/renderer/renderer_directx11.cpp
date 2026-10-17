#include "renderer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <math.h>
#include <string.h>

#include "../core/log.h"

struct Dx11_Color_Vertex
{
    f32 x;
    f32 y;
    f32 z;
    f32 r;
    f32 g;
    f32 b;
};

struct Dx11_Texture_Vertex
{
    f32 x;
    f32 y;
    f32 z;
    f32 u;
    f32 v;
};

struct Dx11_Texture
{
    ID3D11Texture2D* texture;
    ID3D11ShaderResourceView* view;
};

struct Renderer_Directx11_State
{
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain* swap_chain;
    ID3D11RenderTargetView* render_target;
    ID3D11Buffer* color_vertex_buffer;
    ID3D11Buffer* texture_vertex_buffer;
    ID3D11VertexShader* color_vertex_shader;
    ID3D11PixelShader* color_pixel_shader;
    ID3D11InputLayout* color_input_layout;
    ID3D11VertexShader* texture_vertex_shader;
    ID3D11PixelShader* texture_pixel_shader;
    ID3D11InputLayout* texture_input_layout;
    ID3D11SamplerState* sampler;
    Dx11_Texture textures[128];
    u32 texture_count;
    i32 viewport_width;
    i32 viewport_height;
};

static Renderer_Directx11_State g_dx11;

static void Dx11_ReleaseRenderTarget(Renderer_Directx11_State* dx11)
{
    if (dx11->render_target)
    {
        dx11->render_target->Release();
        dx11->render_target = 0;
    }
}

static bool Dx11_CreateRenderTarget(Renderer_Directx11_State* dx11)
{
    ID3D11Texture2D* back_buffer = 0;
    HRESULT hr = dx11->swap_chain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back_buffer);
    if (FAILED(hr))
    {
        LOG_ERROR("IDXGISwapChain::GetBuffer failed");
        return false;
    }

    hr = dx11->device->CreateRenderTargetView(back_buffer, 0, &dx11->render_target);
    back_buffer->Release();

    if (FAILED(hr))
    {
        LOG_ERROR("CreateRenderTargetView failed");
        return false;
    }

    return true;
}

static bool Dx11_CompileShader(const char* source, const char* entry, const char* target, ID3DBlob** blob)
{
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG;
#endif

    ID3DBlob* errors = 0;
    HRESULT hr = D3DCompile(source, lstrlenA(source), 0, 0, 0, entry, target, flags, 0, blob, &errors);

    if (errors)
    {
        LOG_ERROR("%s", (const char*)errors->GetBufferPointer());
        errors->Release();
    }

    return SUCCEEDED(hr);
}

static bool Dx11_CreateColorPipeline(Renderer_Directx11_State* dx11)
{
    const char* shader_source =
        "struct VsIn { float3 position : POSITION; float3 color : COLOR; };"
        "struct PsIn { float4 position : SV_POSITION; float3 color : COLOR; };"
        "PsIn vs_main(VsIn input) {"
        "    PsIn output;"
        "    output.position = float4(input.position, 1.0f);"
        "    output.color = input.color;"
        "    return output;"
        "}"
        "float4 ps_main(PsIn input) : SV_TARGET {"
        "    return float4(input.color, 1.0f);"
        "}";

    ID3DBlob* vertex_blob = 0;
    ID3DBlob* pixel_blob = 0;

    if (!Dx11_CompileShader(shader_source, "vs_main", "vs_5_0", &vertex_blob) ||
        !Dx11_CompileShader(shader_source, "ps_main", "ps_5_0", &pixel_blob))
    {
        return false;
    }

    HRESULT hr = dx11->device->CreateVertexShader(vertex_blob->GetBufferPointer(), vertex_blob->GetBufferSize(), 0, &dx11->color_vertex_shader);
    if (SUCCEEDED(hr))
    {
        hr = dx11->device->CreatePixelShader(pixel_blob->GetBufferPointer(), pixel_blob->GetBufferSize(), 0, &dx11->color_pixel_shader);
    }

    D3D11_INPUT_ELEMENT_DESC input_elements[] =
    {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };

    if (SUCCEEDED(hr))
    {
        hr = dx11->device->CreateInputLayout(input_elements, 2, vertex_blob->GetBufferPointer(), vertex_blob->GetBufferSize(), &dx11->color_input_layout);
    }

    vertex_blob->Release();
    pixel_blob->Release();

    return SUCCEEDED(hr);
}

static bool Dx11_CreateTexturePipeline(Renderer_Directx11_State* dx11)
{
    const char* shader_source =
        "Texture2D source_texture : register(t0);"
        "SamplerState source_sampler : register(s0);"
        "struct VsIn { float3 position : POSITION; float2 uv : TEXCOORD; };"
        "struct PsIn { float4 position : SV_POSITION; float2 uv : TEXCOORD; };"
        "PsIn vs_main(VsIn input) {"
        "    PsIn output;"
        "    output.position = float4(input.position, 1.0f);"
        "    output.uv = input.uv;"
        "    return output;"
        "}"
        "float4 ps_main(PsIn input) : SV_TARGET {"
        "    return source_texture.Sample(source_sampler, input.uv);"
        "}";

    ID3DBlob* vertex_blob = 0;
    ID3DBlob* pixel_blob = 0;

    if (!Dx11_CompileShader(shader_source, "vs_main", "vs_5_0", &vertex_blob) ||
        !Dx11_CompileShader(shader_source, "ps_main", "ps_5_0", &pixel_blob))
    {
        return false;
    }

    HRESULT hr = dx11->device->CreateVertexShader(vertex_blob->GetBufferPointer(), vertex_blob->GetBufferSize(), 0, &dx11->texture_vertex_shader);
    if (SUCCEEDED(hr))
    {
        hr = dx11->device->CreatePixelShader(pixel_blob->GetBufferPointer(), pixel_blob->GetBufferSize(), 0, &dx11->texture_pixel_shader);
    }

    D3D11_INPUT_ELEMENT_DESC input_elements[] =
    {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };

    if (SUCCEEDED(hr))
    {
        hr = dx11->device->CreateInputLayout(input_elements, 2, vertex_blob->GetBufferPointer(), vertex_blob->GetBufferSize(), &dx11->texture_input_layout);
    }

    vertex_blob->Release();
    pixel_blob->Release();

    if (FAILED(hr))
    {
        return false;
    }

    D3D11_SAMPLER_DESC sampler_desc = {};
    sampler_desc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampler_desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.MaxLOD = D3D11_FLOAT32_MAX;

    hr = dx11->device->CreateSamplerState(&sampler_desc, &dx11->sampler);
    return SUCCEEDED(hr);
}

static bool Directx11_Init(Renderer_State* renderer, const Renderer_Desc* desc)
{
    Renderer_Directx11_State* dx11 = &g_dx11;
    *dx11 = {};
    dx11->viewport_width = desc->width;
    dx11->viewport_height = desc->height;

    DXGI_SWAP_CHAIN_DESC swap_desc = {};
    swap_desc.BufferCount = 1;
    swap_desc.BufferDesc.Width = desc->width;
    swap_desc.BufferDesc.Height = desc->height;
    swap_desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swap_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap_desc.OutputWindow = (HWND)desc->native_window;
    swap_desc.SampleDesc.Count = 1;
    swap_desc.Windowed = TRUE;
    swap_desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT create_flags = 0;
#if defined(_DEBUG)
    create_flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    D3D_FEATURE_LEVEL feature_levels[] =
    {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
    };

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        0,
        D3D_DRIVER_TYPE_HARDWARE,
        0,
        create_flags,
        feature_levels,
        3,
        D3D11_SDK_VERSION,
        &swap_desc,
        &dx11->swap_chain,
        &dx11->device,
        0,
        &dx11->context);

    if (FAILED(hr))
    {
        LOG_ERROR("D3D11CreateDeviceAndSwapChain failed");
        return false;
    }

    if (!Dx11_CreateRenderTarget(dx11) ||
        !Dx11_CreateColorPipeline(dx11) ||
        !Dx11_CreateTexturePipeline(dx11))
    {
        return false;
    }

    D3D11_BUFFER_DESC color_buffer_desc = {};
    color_buffer_desc.ByteWidth = sizeof(Dx11_Color_Vertex) * 6;
    color_buffer_desc.Usage = D3D11_USAGE_DYNAMIC;
    color_buffer_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    color_buffer_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    hr = dx11->device->CreateBuffer(&color_buffer_desc, 0, &dx11->color_vertex_buffer);
    if (FAILED(hr))
    {
        LOG_ERROR("CreateBuffer failed for color vertices");
        return false;
    }

    D3D11_BUFFER_DESC texture_buffer_desc = {};
    texture_buffer_desc.ByteWidth = sizeof(Dx11_Texture_Vertex) * 6;
    texture_buffer_desc.Usage = D3D11_USAGE_DYNAMIC;
    texture_buffer_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    texture_buffer_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    hr = dx11->device->CreateBuffer(&texture_buffer_desc, 0, &dx11->texture_vertex_buffer);
    if (FAILED(hr))
    {
        LOG_ERROR("CreateBuffer failed for texture vertices");
        return false;
    }

    renderer->backend = dx11;
    LOG_INFO("DirectX 11 renderer initialized");
    return true;
}

static void Directx11_BeginFrame(Renderer_State* renderer, f32 red, f32 green, f32 blue)
{
    Renderer_Directx11_State* dx11 = (Renderer_Directx11_State*)renderer->backend;
    f32 clear_color[] = { red, green, blue, 1.0f };

    D3D11_VIEWPORT viewport = {};
    viewport.Width = (f32)dx11->viewport_width;
    viewport.Height = (f32)dx11->viewport_height;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    dx11->context->RSSetViewports(1, &viewport);
    dx11->context->OMSetRenderTargets(1, &dx11->render_target, 0);
    dx11->context->ClearRenderTargetView(dx11->render_target, clear_color);
}

static void Directx11_DrawRgbTriangle(Renderer_State* renderer, f32 angle_radians)
{
    Renderer_Directx11_State* dx11 = (Renderer_Directx11_State*)renderer->backend;

    f32 c = cosf(angle_radians);
    f32 s = sinf(angle_radians);

    Dx11_Color_Vertex source_vertices[] =
    {
        {  0.0f,  0.55f, 0.0f, 1.0f, 0.0f, 0.0f },
        {  0.55f, -0.45f, 0.0f, 0.0f, 1.0f, 0.0f },
        { -0.55f, -0.45f, 0.0f, 0.0f, 0.35f, 1.0f },
    };

    Dx11_Color_Vertex vertices[3] = {};
    for (u32 index = 0; index < 3; ++index)
    {
        f32 x = source_vertices[index].x;
        f32 y = source_vertices[index].y;
        vertices[index] = source_vertices[index];
        vertices[index].x = x * c - y * s;
        vertices[index].y = x * s + y * c;
    }

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT hr = dx11->context->Map(dx11->color_vertex_buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr))
    {
        return;
    }

    Dx11_Color_Vertex* target_vertices = (Dx11_Color_Vertex*)mapped.pData;
    target_vertices[0] = vertices[0];
    target_vertices[1] = vertices[1];
    target_vertices[2] = vertices[2];
    dx11->context->Unmap(dx11->color_vertex_buffer, 0);

    UINT stride = sizeof(Dx11_Color_Vertex);
    UINT offset = 0;

    dx11->context->IASetInputLayout(dx11->color_input_layout);
    dx11->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx11->context->IASetVertexBuffers(0, 1, &dx11->color_vertex_buffer, &stride, &offset);
    dx11->context->VSSetShader(dx11->color_vertex_shader, 0, 0);
    dx11->context->PSSetShader(dx11->color_pixel_shader, 0, 0);
    dx11->context->Draw(3, 0);
}

static void Directx11_DrawRect(Renderer_State* renderer, f32 x, f32 y, f32 width, f32 height, f32 red, f32 green, f32 blue)
{
    Renderer_Directx11_State* dx11 = (Renderer_Directx11_State*)renderer->backend;

    f32 left = (x / (f32)dx11->viewport_width) * 2.0f - 1.0f;
    f32 right = ((x + width) / (f32)dx11->viewport_width) * 2.0f - 1.0f;
    f32 top = 1.0f - (y / (f32)dx11->viewport_height) * 2.0f;
    f32 bottom = 1.0f - ((y + height) / (f32)dx11->viewport_height) * 2.0f;

    Dx11_Color_Vertex vertices[] =
    {
        { left,  top,    0.0f, red, green, blue },
        { right, top,    0.0f, red, green, blue },
        { right, bottom, 0.0f, red, green, blue },
        { left,  top,    0.0f, red, green, blue },
        { right, bottom, 0.0f, red, green, blue },
        { left,  bottom, 0.0f, red, green, blue },
    };

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT hr = dx11->context->Map(dx11->color_vertex_buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr))
    {
        return;
    }

    memcpy(mapped.pData, vertices, sizeof(vertices));
    dx11->context->Unmap(dx11->color_vertex_buffer, 0);

    UINT stride = sizeof(Dx11_Color_Vertex);
    UINT offset = 0;

    dx11->context->IASetInputLayout(dx11->color_input_layout);
    dx11->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx11->context->IASetVertexBuffers(0, 1, &dx11->color_vertex_buffer, &stride, &offset);
    dx11->context->VSSetShader(dx11->color_vertex_shader, 0, 0);
    dx11->context->PSSetShader(dx11->color_pixel_shader, 0, 0);
    dx11->context->Draw(6, 0);
}

static Renderer_Texture_Handle Directx11_CreateTexture(Renderer_State* renderer, const Renderer_Texture_Desc* desc)
{
    Renderer_Directx11_State* dx11 = (Renderer_Directx11_State*)renderer->backend;

    if (dx11->texture_count >= 128)
    {
        LOG_ERROR("DirectX texture table is full");
        return {};
    }

    D3D11_TEXTURE2D_DESC texture_desc = {};
    texture_desc.Width = (UINT)desc->width;
    texture_desc.Height = (UINT)desc->height;
    texture_desc.MipLevels = 1;
    texture_desc.ArraySize = 1;
    texture_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texture_desc.SampleDesc.Count = 1;
    texture_desc.Usage = D3D11_USAGE_IMMUTABLE;
    texture_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initial_data = {};
    initial_data.pSysMem = desc->rgba_pixels;
    initial_data.SysMemPitch = (UINT)(desc->width * 4);

    Dx11_Texture* texture = dx11->textures + dx11->texture_count;
    HRESULT hr = dx11->device->CreateTexture2D(&texture_desc, &initial_data, &texture->texture);
    if (FAILED(hr))
    {
        LOG_ERROR("CreateTexture2D failed");
        return {};
    }

    hr = dx11->device->CreateShaderResourceView(texture->texture, 0, &texture->view);
    if (FAILED(hr))
    {
        texture->texture->Release();
        texture->texture = 0;
        LOG_ERROR("CreateShaderResourceView failed");
        return {};
    }

    dx11->texture_count += 1;

    Renderer_Texture_Handle handle = {};
    handle.value = dx11->texture_count;
    return handle;
}

static void Directx11_DrawTexture(Renderer_State* renderer, Renderer_Texture_Handle texture_handle, f32 x, f32 y, f32 width, f32 height)
{
    Renderer_Directx11_State* dx11 = (Renderer_Directx11_State*)renderer->backend;

    if (texture_handle.value == 0 || texture_handle.value > dx11->texture_count)
    {
        return;
    }

    f32 left = (x / (f32)dx11->viewport_width) * 2.0f - 1.0f;
    f32 right = ((x + width) / (f32)dx11->viewport_width) * 2.0f - 1.0f;
    f32 top = 1.0f - (y / (f32)dx11->viewport_height) * 2.0f;
    f32 bottom = 1.0f - ((y + height) / (f32)dx11->viewport_height) * 2.0f;

    Dx11_Texture_Vertex vertices[] =
    {
        { left,  top,    0.0f, 0.0f, 0.0f },
        { right, top,    0.0f, 1.0f, 0.0f },
        { right, bottom, 0.0f, 1.0f, 1.0f },
        { left,  top,    0.0f, 0.0f, 0.0f },
        { right, bottom, 0.0f, 1.0f, 1.0f },
        { left,  bottom, 0.0f, 0.0f, 1.0f },
    };

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT hr = dx11->context->Map(dx11->texture_vertex_buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr))
    {
        return;
    }

    memcpy(mapped.pData, vertices, sizeof(vertices));
    dx11->context->Unmap(dx11->texture_vertex_buffer, 0);

    Dx11_Texture* texture = dx11->textures + (texture_handle.value - 1);
    UINT stride = sizeof(Dx11_Texture_Vertex);
    UINT offset = 0;

    dx11->context->IASetInputLayout(dx11->texture_input_layout);
    dx11->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx11->context->IASetVertexBuffers(0, 1, &dx11->texture_vertex_buffer, &stride, &offset);
    dx11->context->VSSetShader(dx11->texture_vertex_shader, 0, 0);
    dx11->context->PSSetShader(dx11->texture_pixel_shader, 0, 0);
    dx11->context->PSSetShaderResources(0, 1, &texture->view);
    dx11->context->PSSetSamplers(0, 1, &dx11->sampler);
    dx11->context->Draw(6, 0);
}

static void Directx11_EndFrame(Renderer_State* renderer)
{
    Renderer_Directx11_State* dx11 = (Renderer_Directx11_State*)renderer->backend;
    dx11->swap_chain->Present(1, 0);
}

static void Directx11_Shutdown(Renderer_State* renderer)
{
    Renderer_Directx11_State* dx11 = (Renderer_Directx11_State*)renderer->backend;

    if (!dx11)
    {
        return;
    }

    for (u32 index = 0; index < dx11->texture_count; ++index)
    {
        if (dx11->textures[index].view) { dx11->textures[index].view->Release(); }
        if (dx11->textures[index].texture) { dx11->textures[index].texture->Release(); }
    }

    Dx11_ReleaseRenderTarget(dx11);

    if (dx11->sampler) { dx11->sampler->Release(); }
    if (dx11->texture_input_layout) { dx11->texture_input_layout->Release(); }
    if (dx11->texture_pixel_shader) { dx11->texture_pixel_shader->Release(); }
    if (dx11->texture_vertex_shader) { dx11->texture_vertex_shader->Release(); }
    if (dx11->color_input_layout) { dx11->color_input_layout->Release(); }
    if (dx11->color_pixel_shader) { dx11->color_pixel_shader->Release(); }
    if (dx11->color_vertex_shader) { dx11->color_vertex_shader->Release(); }
    if (dx11->texture_vertex_buffer) { dx11->texture_vertex_buffer->Release(); }
    if (dx11->color_vertex_buffer) { dx11->color_vertex_buffer->Release(); }
    if (dx11->swap_chain) { dx11->swap_chain->Release(); }
    if (dx11->context) { dx11->context->Release(); }
    if (dx11->device) { dx11->device->Release(); }

    *dx11 = {};
    renderer->backend = 0;
}

Renderer_Api Renderer_GetDirectx11Api(void)
{
    Renderer_Api api = {};
    api.init = Directx11_Init;
    api.begin_frame = Directx11_BeginFrame;
    api.draw_rgb_triangle = Directx11_DrawRgbTriangle;
    api.draw_rect = Directx11_DrawRect;
    api.create_texture = Directx11_CreateTexture;
    api.draw_texture = Directx11_DrawTexture;
    api.end_frame = Directx11_EndFrame;
    api.shutdown = Directx11_Shutdown;
    return api;
}
