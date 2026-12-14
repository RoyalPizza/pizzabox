#include "renderer/renderer.hpp"

#include "core/log.hpp"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#include <math.h>
#include <stdint.h>
#include <string.h>

constexpr uint32_t DIRECTX11_MAX_TEXTURES = 128;
constexpr uint32_t TRIANGLE_VERTEX_COUNT = 3;
constexpr uint32_t QUAD_VERTEX_COUNT = 6;
constexpr uint32_t RGBA_BYTES_PER_PIXEL = 4;
constexpr UINT SWAP_CHAIN_BUFFER_COUNT = 1;
constexpr UINT PRESENT_SYNC_INTERVAL = 1;

constexpr const char* COLOR_SHADER_SOURCE =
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

constexpr const char* TEXTURE_SHADER_SOURCE =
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

struct Directx11ColorVertex
{
    float x;
    float y;
    float z;
    float red;
    float green;
    float blue;
};

struct Directx11TextureVertex
{
    float x;
    float y;
    float z;
    float u;
    float v;
};

// A rectangle in normalized device coordinates (-1 to 1).
struct Directx11DeviceRect
{
    float left;
    float right;
    float top;
    float bottom;
};

struct Directx11Texture
{
    ID3D11Texture2D* texture;
    ID3D11ShaderResourceView* view;
};

struct Directx11State
{
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain* swap_chain;
    ID3D11RenderTargetView* render_target;
    ID3D11VertexShader* color_vertex_shader;
    ID3D11PixelShader* color_pixel_shader;
    ID3D11InputLayout* color_input_layout;
    ID3D11VertexShader* texture_vertex_shader;
    ID3D11PixelShader* texture_pixel_shader;
    ID3D11InputLayout* texture_input_layout;
    ID3D11SamplerState* sampler;
    ID3D11Buffer* color_vertex_buffer;
    ID3D11Buffer* texture_vertex_buffer;
    Directx11Texture textures[DIRECTX11_MAX_TEXTURES];
    uint32_t texture_count;
    int32_t viewport_width;
    int32_t viewport_height;
};

constexpr Directx11ColorVertex TRIANGLE_VERTICES[TRIANGLE_VERTEX_COUNT] = {
    { 0.0f, 0.55f, 0.0f, 1.0f, 0.0f, 0.0f },
    { 0.55f, -0.45f, 0.0f, 0.0f, 1.0f, 0.0f },
    { -0.55f, -0.45f, 0.0f, 0.0f, 0.35f, 1.0f },
};

constexpr D3D11_INPUT_ELEMENT_DESC COLOR_INPUT_ELEMENTS[] = {
    { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    { "COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT,
      D3D11_INPUT_PER_VERTEX_DATA, 0 },
};

constexpr D3D11_INPUT_ELEMENT_DESC TEXTURE_INPUT_ELEMENTS[] = {
    { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT,
      D3D11_INPUT_PER_VERTEX_DATA, 0 },
};

constexpr D3D_FEATURE_LEVEL FEATURE_LEVELS[] = {
    D3D_FEATURE_LEVEL_11_0,
    D3D_FEATURE_LEVEL_10_1,
    D3D_FEATURE_LEVEL_10_0,
};

// The renderer is single-instance: there is one window and one device.
static Directx11State directx11_state;

static bool directx11_create_device(Directx11State* directx11,
                                    const RendererDescription& description);
static bool directx11_create_render_target(Directx11State* directx11);
static bool directx11_compile_shader(const char* source,
                                     const char* entry,
                                     const char* target,
                                     ID3DBlob** blob);
static bool directx11_create_shaders(Directx11State* directx11,
                                     const char* source,
                                     const D3D11_INPUT_ELEMENT_DESC* input_elements,
                                     UINT input_element_count,
                                     ID3D11VertexShader** vertex_shader,
                                     ID3D11PixelShader** pixel_shader,
                                     ID3D11InputLayout** input_layout);
static bool directx11_create_sampler(Directx11State* directx11);
static bool directx11_create_vertex_buffer(Directx11State* directx11,
                                           UINT byte_width,
                                           ID3D11Buffer** buffer);
static bool directx11_upload_vertices(Directx11State* directx11,
                                      ID3D11Buffer* buffer,
                                      const void* vertices,
                                      uint64_t size);
static Directx11DeviceRect directx11_to_device_rect(const Directx11State& directx11,
                                                    RendererRect rect);
static void directx11_release(IUnknown** object);
static void directx11_release_all(Directx11State* directx11);

bool renderer_init(RendererState* renderer, const RendererDescription& description)
{
    Directx11State* directx11 = &directx11_state;
    *directx11 = {};
    directx11->viewport_width = description.width;
    directx11->viewport_height = description.height;

    UINT color_buffer_size = sizeof(Directx11ColorVertex) * QUAD_VERTEX_COUNT;
    UINT texture_buffer_size = sizeof(Directx11TextureVertex) * QUAD_VERTEX_COUNT;

    bool created = directx11_create_device(directx11, description) &&
                   directx11_create_render_target(directx11) &&
                   directx11_create_shaders(directx11,
                                            COLOR_SHADER_SOURCE,
                                            COLOR_INPUT_ELEMENTS,
                                            ARRAYSIZE(COLOR_INPUT_ELEMENTS),
                                            &directx11->color_vertex_shader,
                                            &directx11->color_pixel_shader,
                                            &directx11->color_input_layout) &&
                   directx11_create_shaders(directx11,
                                            TEXTURE_SHADER_SOURCE,
                                            TEXTURE_INPUT_ELEMENTS,
                                            ARRAYSIZE(TEXTURE_INPUT_ELEMENTS),
                                            &directx11->texture_vertex_shader,
                                            &directx11->texture_pixel_shader,
                                            &directx11->texture_input_layout) &&
                   directx11_create_sampler(directx11) &&
                   directx11_create_vertex_buffer(directx11,
                                                  color_buffer_size,
                                                  &directx11->color_vertex_buffer) &&
                   directx11_create_vertex_buffer(directx11,
                                                  texture_buffer_size,
                                                  &directx11->texture_vertex_buffer);

    if (!created)
    {
        directx11_release_all(directx11);
        return false;
    }

    renderer->backend = directx11;
    log_info("DirectX 11 renderer initialized");
    return true;
}

void renderer_begin_frame(RendererState* renderer, RendererColor clear_color)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    float clear_rgba[] = { clear_color.red, clear_color.green, clear_color.blue, 1.0f };

    D3D11_VIEWPORT viewport = {};
    viewport.Width = (float)directx11->viewport_width;
    viewport.Height = (float)directx11->viewport_height;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    directx11->context->RSSetViewports(1, &viewport);
    directx11->context->OMSetRenderTargets(1, &directx11->render_target, nullptr);
    directx11->context->ClearRenderTargetView(directx11->render_target, clear_rgba);
}

void renderer_draw_rgb_triangle(RendererState* renderer, float angle_radians)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    float cosine = cosf(angle_radians);
    float sine = sinf(angle_radians);

    Directx11ColorVertex vertices[TRIANGLE_VERTEX_COUNT] = {};
    for (uint32_t index = 0; index < TRIANGLE_VERTEX_COUNT; ++index)
    {
        float x = TRIANGLE_VERTICES[index].x;
        float y = TRIANGLE_VERTICES[index].y;
        vertices[index] = TRIANGLE_VERTICES[index];
        vertices[index].x = x * cosine - y * sine;
        vertices[index].y = x * sine + y * cosine;
    }

    if (!directx11_upload_vertices(directx11,
                                   directx11->color_vertex_buffer,
                                   vertices,
                                   sizeof(vertices)))
    {
        return;
    }

    UINT stride = sizeof(Directx11ColorVertex);
    UINT offset = 0;

    directx11->context->IASetInputLayout(directx11->color_input_layout);
    directx11->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    directx11->context->IASetVertexBuffers(0,
                                           1,
                                           &directx11->color_vertex_buffer,
                                           &stride,
                                           &offset);
    directx11->context->VSSetShader(directx11->color_vertex_shader, nullptr, 0);
    directx11->context->PSSetShader(directx11->color_pixel_shader, nullptr, 0);
    directx11->context->Draw(TRIANGLE_VERTEX_COUNT, 0);
}

void renderer_draw_rect(RendererState* renderer, RendererRect rect, RendererColor color)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    Directx11DeviceRect device = directx11_to_device_rect(*directx11, rect);

    Directx11ColorVertex vertices[QUAD_VERTEX_COUNT] = {
        { device.left, device.top, 0.0f, color.red, color.green, color.blue },
        { device.right, device.top, 0.0f, color.red, color.green, color.blue },
        { device.right, device.bottom, 0.0f, color.red, color.green, color.blue },
        { device.left, device.top, 0.0f, color.red, color.green, color.blue },
        { device.right, device.bottom, 0.0f, color.red, color.green, color.blue },
        { device.left, device.bottom, 0.0f, color.red, color.green, color.blue },
    };

    if (!directx11_upload_vertices(directx11,
                                   directx11->color_vertex_buffer,
                                   vertices,
                                   sizeof(vertices)))
    {
        return;
    }

    UINT stride = sizeof(Directx11ColorVertex);
    UINT offset = 0;

    directx11->context->IASetInputLayout(directx11->color_input_layout);
    directx11->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    directx11->context->IASetVertexBuffers(0,
                                           1,
                                           &directx11->color_vertex_buffer,
                                           &stride,
                                           &offset);
    directx11->context->VSSetShader(directx11->color_vertex_shader, nullptr, 0);
    directx11->context->PSSetShader(directx11->color_pixel_shader, nullptr, 0);
    directx11->context->Draw(QUAD_VERTEX_COUNT, 0);
}

RendererTextureHandle renderer_create_texture(RendererState* renderer,
                                              const RendererTextureDescription& description)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (directx11->texture_count >= DIRECTX11_MAX_TEXTURES)
    {
        log_error("DirectX texture table is full");
        return {};
    }

    D3D11_TEXTURE2D_DESC texture_description = {};
    texture_description.Width = (UINT)description.width;
    texture_description.Height = (UINT)description.height;
    texture_description.MipLevels = 1;
    texture_description.ArraySize = 1;
    texture_description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texture_description.SampleDesc.Count = 1;
    texture_description.Usage = D3D11_USAGE_IMMUTABLE;
    texture_description.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initial_data = {};
    initial_data.pSysMem = description.rgba_pixels;
    initial_data.SysMemPitch = (UINT)description.width * RGBA_BYTES_PER_PIXEL;

    Directx11Texture* texture = directx11->textures + directx11->texture_count;
    HRESULT result = directx11->device->CreateTexture2D(&texture_description,
                                                        &initial_data,
                                                        &texture->texture);
    if (FAILED(result))
    {
        log_error("CreateTexture2D failed");
        return {};
    }

    result = directx11->device->CreateShaderResourceView(texture->texture,
                                                         nullptr,
                                                         &texture->view);
    if (FAILED(result))
    {
        directx11_release((IUnknown**)&texture->texture);
        log_error("CreateShaderResourceView failed");
        return {};
    }

    directx11->texture_count += 1;

    RendererTextureHandle handle = {};
    handle.value = directx11->texture_count;
    return handle;
}

void renderer_draw_texture(RendererState* renderer,
                           RendererTextureHandle texture_handle,
                           RendererRect rect)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (texture_handle.value == 0 || texture_handle.value > directx11->texture_count)
    {
        return;
    }

    Directx11DeviceRect device = directx11_to_device_rect(*directx11, rect);

    Directx11TextureVertex vertices[QUAD_VERTEX_COUNT] = {
        { device.left, device.top, 0.0f, 0.0f, 0.0f },
        { device.right, device.top, 0.0f, 1.0f, 0.0f },
        { device.right, device.bottom, 0.0f, 1.0f, 1.0f },
        { device.left, device.top, 0.0f, 0.0f, 0.0f },
        { device.right, device.bottom, 0.0f, 1.0f, 1.0f },
        { device.left, device.bottom, 0.0f, 0.0f, 1.0f },
    };

    if (!directx11_upload_vertices(directx11,
                                   directx11->texture_vertex_buffer,
                                   vertices,
                                   sizeof(vertices)))
    {
        return;
    }

    Directx11Texture* texture = directx11->textures + (texture_handle.value - 1);
    UINT stride = sizeof(Directx11TextureVertex);
    UINT offset = 0;

    directx11->context->IASetInputLayout(directx11->texture_input_layout);
    directx11->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    directx11->context->IASetVertexBuffers(0,
                                           1,
                                           &directx11->texture_vertex_buffer,
                                           &stride,
                                           &offset);
    directx11->context->VSSetShader(directx11->texture_vertex_shader, nullptr, 0);
    directx11->context->PSSetShader(directx11->texture_pixel_shader, nullptr, 0);
    directx11->context->PSSetShaderResources(0, 1, &texture->view);
    directx11->context->PSSetSamplers(0, 1, &directx11->sampler);
    directx11->context->Draw(QUAD_VERTEX_COUNT, 0);
}

void renderer_end_frame(RendererState* renderer)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    HRESULT result = directx11->swap_chain->Present(PRESENT_SYNC_INTERVAL, 0);
    if (FAILED(result))
    {
        log_error("IDXGISwapChain::Present failed (0x%08lx)", (unsigned long)result);
    }
}

void renderer_shutdown(RendererState* renderer)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (!directx11)
    {
        return;
    }

    directx11_release_all(directx11);
    renderer->backend = nullptr;
}

static bool directx11_create_device(Directx11State* directx11,
                                    const RendererDescription& description)
{
    DXGI_SWAP_CHAIN_DESC swap_chain_description = {};
    swap_chain_description.BufferCount = SWAP_CHAIN_BUFFER_COUNT;
    swap_chain_description.BufferDesc.Width = (UINT)description.width;
    swap_chain_description.BufferDesc.Height = (UINT)description.height;
    swap_chain_description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swap_chain_description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap_chain_description.OutputWindow = (HWND)description.native_window;
    swap_chain_description.SampleDesc.Count = 1;
    swap_chain_description.Windowed = TRUE;
    swap_chain_description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT create_flags = 0;
#ifndef NDEBUG
    create_flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    HRESULT result = D3D11CreateDeviceAndSwapChain(nullptr,
                                                   D3D_DRIVER_TYPE_HARDWARE,
                                                   nullptr,
                                                   create_flags,
                                                   FEATURE_LEVELS,
                                                   ARRAYSIZE(FEATURE_LEVELS),
                                                   D3D11_SDK_VERSION,
                                                   &swap_chain_description,
                                                   &directx11->swap_chain,
                                                   &directx11->device,
                                                   nullptr,
                                                   &directx11->context);

    if (FAILED(result))
    {
        log_error("D3D11CreateDeviceAndSwapChain failed (0x%08lx)", (unsigned long)result);
        return false;
    }

    return true;
}

static bool directx11_create_render_target(Directx11State* directx11)
{
    ID3D11Texture2D* back_buffer = nullptr;
    HRESULT result = directx11->swap_chain->GetBuffer(0,
                                                      __uuidof(ID3D11Texture2D),
                                                      (void**)&back_buffer);
    if (FAILED(result))
    {
        log_error("IDXGISwapChain::GetBuffer failed");
        return false;
    }

    result = directx11->device->CreateRenderTargetView(back_buffer,
                                                       nullptr,
                                                       &directx11->render_target);
    back_buffer->Release();

    if (FAILED(result))
    {
        log_error("CreateRenderTargetView failed");
        return false;
    }

    return true;
}

static bool directx11_compile_shader(const char* source,
                                     const char* entry,
                                     const char* target,
                                     ID3DBlob** blob)
{
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#ifndef NDEBUG
    flags |= D3DCOMPILE_DEBUG;
#endif

    ID3DBlob* errors = nullptr;
    HRESULT result = D3DCompile(source, strlen(source), nullptr, nullptr, nullptr,
                                entry, target, flags, 0, blob, &errors);

    if (errors)
    {
        log_error("%s", (const char*)errors->GetBufferPointer());
        errors->Release();
    }

    if (FAILED(result))
    {
        log_error("Shader '%s' (%s) failed to compile", entry, target);
        return false;
    }

    return true;
}

static bool directx11_create_shaders(Directx11State* directx11,
                                     const char* source,
                                     const D3D11_INPUT_ELEMENT_DESC* input_elements,
                                     UINT input_element_count,
                                     ID3D11VertexShader** vertex_shader,
                                     ID3D11PixelShader** pixel_shader,
                                     ID3D11InputLayout** input_layout)
{
    ID3DBlob* vertex_blob = nullptr;
    ID3DBlob* pixel_blob = nullptr;

    if (!directx11_compile_shader(source, "vs_main", "vs_5_0", &vertex_blob))
    {
        return false;
    }

    if (!directx11_compile_shader(source, "ps_main", "ps_5_0", &pixel_blob))
    {
        vertex_blob->Release();
        return false;
    }

    const void* vertex_code = vertex_blob->GetBufferPointer();
    SIZE_T vertex_code_size = vertex_blob->GetBufferSize();

    HRESULT result = directx11->device->CreateVertexShader(vertex_code,
                                                           vertex_code_size,
                                                           nullptr,
                                                           vertex_shader);
    if (SUCCEEDED(result))
    {
        result = directx11->device->CreatePixelShader(pixel_blob->GetBufferPointer(),
                                                      pixel_blob->GetBufferSize(),
                                                      nullptr,
                                                      pixel_shader);
    }

    if (SUCCEEDED(result))
    {
        result = directx11->device->CreateInputLayout(input_elements,
                                                      input_element_count,
                                                      vertex_code,
                                                      vertex_code_size,
                                                      input_layout);
    }

    vertex_blob->Release();
    pixel_blob->Release();

    if (FAILED(result))
    {
        log_error("Creating shaders or input layout failed (0x%08lx)", (unsigned long)result);
        return false;
    }

    return true;
}

static bool directx11_create_sampler(Directx11State* directx11)
{
    D3D11_SAMPLER_DESC sampler_description = {};
    sampler_description.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampler_description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.MaxLOD = D3D11_FLOAT32_MAX;

    HRESULT result = directx11->device->CreateSamplerState(&sampler_description,
                                                           &directx11->sampler);
    if (FAILED(result))
    {
        log_error("CreateSamplerState failed");
        return false;
    }

    return true;
}

static bool directx11_create_vertex_buffer(Directx11State* directx11,
                                           UINT byte_width,
                                           ID3D11Buffer** buffer)
{
    D3D11_BUFFER_DESC buffer_description = {};
    buffer_description.ByteWidth = byte_width;
    buffer_description.Usage = D3D11_USAGE_DYNAMIC;
    buffer_description.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    buffer_description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    HRESULT result = directx11->device->CreateBuffer(&buffer_description, nullptr, buffer);
    if (FAILED(result))
    {
        log_error("CreateBuffer failed for a vertex buffer of %u bytes", byte_width);
        return false;
    }

    return true;
}

static bool directx11_upload_vertices(Directx11State* directx11,
                                      ID3D11Buffer* buffer,
                                      const void* vertices,
                                      uint64_t size)
{
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT result = directx11->context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(result))
    {
        log_error("Mapping a vertex buffer failed");
        return false;
    }

    memcpy(mapped.pData, vertices, (size_t)size);
    directx11->context->Unmap(buffer, 0);
    return true;
}

static Directx11DeviceRect directx11_to_device_rect(const Directx11State& directx11,
                                                    RendererRect rect)
{
    float width = (float)directx11.viewport_width;
    float height = (float)directx11.viewport_height;

    Directx11DeviceRect device = {};
    device.left = (rect.x / width) * 2.0f - 1.0f;
    device.right = ((rect.x + rect.width) / width) * 2.0f - 1.0f;
    device.top = 1.0f - (rect.y / height) * 2.0f;
    device.bottom = 1.0f - ((rect.y + rect.height) / height) * 2.0f;
    return device;
}

static void directx11_release(IUnknown** object)
{
    if (*object)
    {
        (*object)->Release();
        *object = nullptr;
    }
}

// Releases everything in reverse order of creation. Safe on a partly created state.
static void directx11_release_all(Directx11State* directx11)
{
    for (uint32_t index = directx11->texture_count; index > 0; --index)
    {
        directx11_release((IUnknown**)&directx11->textures[index - 1].view);
        directx11_release((IUnknown**)&directx11->textures[index - 1].texture);
    }

    directx11_release((IUnknown**)&directx11->texture_vertex_buffer);
    directx11_release((IUnknown**)&directx11->color_vertex_buffer);
    directx11_release((IUnknown**)&directx11->sampler);
    directx11_release((IUnknown**)&directx11->texture_input_layout);
    directx11_release((IUnknown**)&directx11->texture_pixel_shader);
    directx11_release((IUnknown**)&directx11->texture_vertex_shader);
    directx11_release((IUnknown**)&directx11->color_input_layout);
    directx11_release((IUnknown**)&directx11->color_pixel_shader);
    directx11_release((IUnknown**)&directx11->color_vertex_shader);
    directx11_release((IUnknown**)&directx11->render_target);
    directx11_release((IUnknown**)&directx11->context);
    directx11_release((IUnknown**)&directx11->swap_chain);
    directx11_release((IUnknown**)&directx11->device);

    *directx11 = {};
}
