#include "renderer/renderer.hpp"

#include "core/log.hpp"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>

#include <stdint.h>
#include <string.h>

// One quad batcher: every draw call writes a quad (4 vertices) straight into the mapped GPU
// vertex buffer. The batch is unmapped and drawn with one DrawIndexed when it is full, when a
// ninth texture is needed, or at the end of the frame. Up to BATCH_TEXTURE_SLOTS textures are
// bound at once and each vertex says which one it samples, so mixing sprites, text and
// rectangles doesn't split batches. Untextured shapes sample a 1x1 white texture.

constexpr uint32_t DIRECTX11_MAX_TEXTURES = 256;

// A texture handle's value is (generation << TEXTURE_GENERATION_SHIFT) | (slot + 1).
constexpr uint32_t TEXTURE_GENERATION_SHIFT = 16;
constexpr uint32_t TEXTURE_SLOT_MASK = (1u << TEXTURE_GENERATION_SHIFT) - 1;
constexpr uint32_t TEXTURE_GENERATION_MASK = 0xffff;
static_assert(DIRECTX11_MAX_TEXTURES < TEXTURE_SLOT_MASK, "texture slots must fit the handle");
constexpr uint32_t BATCH_TEXTURE_SLOTS = 8;
constexpr uint32_t VERTICES_PER_QUAD = 4;
constexpr uint32_t INDICES_PER_QUAD = 6;

// 16-bit indices reach 65536 vertices, which is 16384 quads.
constexpr uint32_t BATCH_MAX_QUADS = 16384;
constexpr uint32_t BATCH_MAX_INDICES = BATCH_MAX_QUADS * INDICES_PER_QUAD;

// The GPU vertex buffer is a ring of several batches. A new batch maps the space after the ones
// the GPU may still be reading (no stall), and the buffer is only discarded when it wraps.
constexpr uint32_t VERTEX_RING_BATCHES = 4;
constexpr uint32_t VERTEX_RING_QUADS = BATCH_MAX_QUADS * VERTEX_RING_BATCHES;

constexpr UINT SWAP_CHAIN_BUFFER_COUNT = 2;

// How many frames the CPU may get ahead of the screen. Each extra frame is a frame of input lag;
// renderer_wait_for_frame waits until the swap chain is below this.
constexpr UINT MAX_FRAME_LATENCY = 2;
constexpr DWORD FRAME_WAIT_TIMEOUT_MILLISECONDS = 1000;
constexpr DXGI_FORMAT BACK_BUFFER_FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr uint32_t RGBA_BYTES_PER_PIXEL = 4;
constexpr float COLOR_CHANNEL_MAX = 255.0f;
constexpr int ADAPTER_NAME_LENGTH = 128;

// GPU timestamps are read back a few frames later, so each frame in flight has its own queries.
constexpr uint32_t GPU_TIMER_FRAMES = 4;
constexpr double MILLISECONDS_PER_SECOND = 1000.0;
constexpr SIZE_T DEBUG_MESSAGE_MAX_SIZE = 4096;
constexpr uint32_t WHITE_PIXEL = 0xffffffff;
constexpr UINT ALL_SAMPLES = 0xffffffff;

constexpr const char* SHADER_SOURCE =
    "cbuffer FrameConstants : register(b0)\n"
    "{\n"
    "    float2 pixels_to_device;\n"
    "    float2 unused;\n"
    "};\n"
    "\n"
    "Texture2D textures[8] : register(t0);\n"
    "SamplerState point_sampler : register(s0);\n"
    "\n"
    "struct VsIn\n"
    "{\n"
    "    float2 position : POSITION;\n"
    "    float2 uv : TEXCOORD;\n"
    "    float4 color : COLOR;\n"
    "    uint texture_slot : TEXTURE_SLOT;\n"
    "};\n"
    "\n"
    "struct PsIn\n"
    "{\n"
    "    float4 position : SV_POSITION;\n"
    "    float2 uv : TEXCOORD;\n"
    "    float4 color : COLOR;\n"
    "    nointerpolation uint texture_slot : TEXTURE_SLOT;\n"
    "};\n"
    "\n"
    "PsIn vs_main(VsIn input)\n"
    "{\n"
    "    PsIn output;\n"
    "    output.position = float4(input.position.x * pixels_to_device.x - 1.0f,\n"
    "                             1.0f - input.position.y * pixels_to_device.y,\n"
    "                             0.0f,\n"
    "                             1.0f);\n"
    "    output.uv = input.uv;\n"
    "    output.color = input.color;\n"
    "    output.texture_slot = input.texture_slot;\n"
    "    return output;\n"
    "}\n"
    "\n"
    "// Shader model 5.0 can't index a texture array with a per-pixel value, so switch over\n"
    "// the slots. SampleLevel avoids derivatives inside the branch; textures have no mips.\n"
    "float4 sample_slot(uint slot, float2 uv)\n"
    "{\n"
    "    switch (slot)\n"
    "    {\n"
    "        case 0: return textures[0].SampleLevel(point_sampler, uv, 0);\n"
    "        case 1: return textures[1].SampleLevel(point_sampler, uv, 0);\n"
    "        case 2: return textures[2].SampleLevel(point_sampler, uv, 0);\n"
    "        case 3: return textures[3].SampleLevel(point_sampler, uv, 0);\n"
    "        case 4: return textures[4].SampleLevel(point_sampler, uv, 0);\n"
    "        case 5: return textures[5].SampleLevel(point_sampler, uv, 0);\n"
    "        case 6: return textures[6].SampleLevel(point_sampler, uv, 0);\n"
    "        default: return textures[7].SampleLevel(point_sampler, uv, 0);\n"
    "    }\n"
    "}\n"
    "\n"
    "float4 ps_main(PsIn input) : SV_TARGET\n"
    "{\n"
    "    return sample_slot(input.texture_slot, input.uv) * input.color;\n"
    "}\n";

struct Directx11Vertex
{
    float x;
    float y;
    float u;
    float v;
    uint32_t color;
    uint32_t texture_slot;
};

struct Directx11FrameConstants
{
    float pixels_to_device_x;
    float pixels_to_device_y;
    float unused_x;
    float unused_y;
};

// A texture slot. The generation counts how often the slot was reused, so handles to an older
// texture in the same slot are rejected.
struct Directx11Texture
{
    ID3D11Texture2D* texture;
    ID3D11ShaderResourceView* view;
    int32_t width;
    int32_t height;
    uint32_t generation;
};

struct Directx11GpuTimer
{
    ID3D11Query* disjoint;
    ID3D11Query* start;
    ID3D11Query* end;
    bool pending;
};

struct Directx11State
{
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain2* swap_chain;
    UINT swap_chain_flags;
    HANDLE frame_latency_waitable;

    // The waitable object is only signalled by presents, so waiting twice without a present in
    // between (a minimized window skips frames) would block until the timeout.
    bool presented_since_wait;
    ID3D11RenderTargetView* render_target;
    ID3D11VertexShader* vertex_shader;
    ID3D11PixelShader* pixel_shader;
    ID3D11InputLayout* input_layout;
    ID3D11SamplerState* sampler;
    ID3D11BlendState* blend_state;
    ID3D11RasterizerState* rasterizer_state;
    ID3D11Buffer* vertex_buffer;
    ID3D11Buffer* index_buffer;
    ID3D11Buffer* constant_buffer;

    // Slots up to texture_count have been used; a slot with no view is free.
    Directx11Texture textures[DIRECTX11_MAX_TEXTURES];
    uint32_t texture_count;
    RendererTextureHandle white_texture;

    int32_t width;
    int32_t height;
    bool vsync;
    bool tearing_supported;
    bool device_lost;

    // Debug builds only: the debug layer's message queue, drained into the log every frame.
    ID3D11InfoQueue* info_queue;

    // Points into the mapped vertex buffer while a batch is open, otherwise nullptr.
    Directx11Vertex* batch_vertices;
    uint32_t batch_quad_count;
    uint32_t batch_textures[BATCH_TEXTURE_SLOTS];
    uint32_t batch_texture_count;
    uint32_t vertex_ring_quad_offset;

    RendererFrameStats frame_stats;
    RendererFrameStats last_frame_stats;

    Directx11GpuTimer gpu_timers[GPU_TIMER_FRAMES];
    uint32_t gpu_timer_frame;
    RendererGpuTime gpu_time;
};

constexpr D3D11_INPUT_ELEMENT_DESC INPUT_ELEMENTS[] = {
    { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT,
      D3D11_INPUT_PER_VERTEX_DATA, 0 },
    { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_APPEND_ALIGNED_ELEMENT,
      D3D11_INPUT_PER_VERTEX_DATA, 0 },
    { "TEXTURE_SLOT", 0, DXGI_FORMAT_R32_UINT, 0, D3D11_APPEND_ALIGNED_ELEMENT,
      D3D11_INPUT_PER_VERTEX_DATA, 0 },
};

constexpr D3D_FEATURE_LEVEL FEATURE_LEVELS[] = {
    D3D_FEATURE_LEVEL_11_0,
    D3D_FEATURE_LEVEL_10_1,
    D3D_FEATURE_LEVEL_10_0,
};

// The renderer is single-instance: there is one window and one device.
static Directx11State directx11_state;

// The quad index pattern, filled once at init and uploaded to an immutable index buffer.
static uint16_t quad_indices[BATCH_MAX_INDICES];

static IDXGIAdapter1* directx11_find_fast_adapter();
static bool directx11_create_device(Directx11State* directx11);
static bool directx11_create_swap_chain(Directx11State* directx11, HWND window);
static bool directx11_create_render_target(Directx11State* directx11);
static bool directx11_compile_shader(const char* entry, const char* target, ID3DBlob** blob);
static bool directx11_create_shaders(Directx11State* directx11);
static bool directx11_create_states(Directx11State* directx11);
static bool directx11_create_buffers(Directx11State* directx11);
static void directx11_update_frame_constants(Directx11State* directx11);
static void directx11_log_debug_messages(Directx11State* directx11);
static bool directx11_create_gpu_timers(Directx11State* directx11);
static void directx11_read_gpu_timers(Directx11State* directx11);
static void directx11_bind_pipeline(Directx11State* directx11);
static Directx11Texture* directx11_find_texture(Directx11State* directx11,
                                                RendererTextureHandle texture);
static uint32_t directx11_texture_slot(Directx11State* directx11, uint32_t texture_value);
static bool directx11_open_batch(Directx11State* directx11);
static Directx11Vertex* directx11_reserve_quad(Directx11State* directx11,
                                               uint32_t texture_value,
                                               uint32_t* slot);
static void directx11_flush(Directx11State* directx11);
static uint32_t directx11_pack_color(RendererColor color);
static uint32_t directx11_pack_channel(float value);
static bool directx11_check_result(Directx11State* directx11, HRESULT result, const char* action);
static void directx11_release(IUnknown** object);
static void directx11_release_all(Directx11State* directx11);

bool renderer_init(RendererState* renderer, const RendererDescription& description)
{
    Directx11State* directx11 = &directx11_state;
    *directx11 = {};
    directx11->width = description.width;
    directx11->height = description.height;
    directx11->vsync = description.vsync;
    directx11->vertex_ring_quad_offset = VERTEX_RING_QUADS;
    directx11->presented_since_wait = true;

    bool created = directx11_create_device(directx11) &&
                   directx11_create_swap_chain(directx11, (HWND)description.native_window) &&
                   directx11_create_render_target(directx11) &&
                   directx11_create_shaders(directx11) &&
                   directx11_create_states(directx11) &&
                   directx11_create_buffers(directx11) &&
                   directx11_create_gpu_timers(directx11);

    if (!created)
    {
        directx11_release_all(directx11);
        return false;
    }

    renderer->backend = directx11;

    RendererTextureDescription white = {};
    white.width = 1;
    white.height = 1;
    white.rgba_pixels = &WHITE_PIXEL;
    directx11->white_texture = renderer_create_texture(renderer, white);
    if (directx11->white_texture.value == 0)
    {
        directx11_release_all(directx11);
        renderer->backend = nullptr;
        return false;
    }

    directx11_update_frame_constants(directx11);
    log_info("DirectX 11 renderer initialized (tearing %s)",
             directx11->tearing_supported ? "supported" : "not supported");
    return true;
}

bool renderer_resize(RendererState* renderer, int32_t width, int32_t height)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (width <= 0 || height <= 0)
    {
        return true;
    }

    if (width == directx11->width && height == directx11->height)
    {
        return true;
    }

    // The swap chain can't resize while a view of its back buffer exists.
    directx11->context->OMSetRenderTargets(0, nullptr, nullptr);
    directx11_release((IUnknown**)&directx11->render_target);

    HRESULT result = directx11->swap_chain->ResizeBuffers(0,
                                                          (UINT)width,
                                                          (UINT)height,
                                                          DXGI_FORMAT_UNKNOWN,
                                                          directx11->swap_chain_flags);
    if (!directx11_check_result(directx11, result, "IDXGISwapChain::ResizeBuffers"))
    {
        return false;
    }

    if (!directx11_create_render_target(directx11))
    {
        return false;
    }

    directx11->width = width;
    directx11->height = height;
    directx11_update_frame_constants(directx11);
    return true;
}

void renderer_set_vsync(RendererState* renderer, bool vsync)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    directx11->vsync = vsync;
}

void renderer_wait_for_frame(RendererState* renderer)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (!directx11->presented_since_wait)
    {
        return;
    }

    directx11->presented_since_wait = false;

    // Keeps Present from blocking later and input lag at MAX_FRAME_LATENCY frames.
    DWORD wait = WaitForSingleObjectEx(directx11->frame_latency_waitable,
                                       FRAME_WAIT_TIMEOUT_MILLISECONDS,
                                       TRUE);
    if (wait == WAIT_TIMEOUT)
    {
        log_warning("Waited over %lu ms for the swap chain", FRAME_WAIT_TIMEOUT_MILLISECONDS);
    }
}

void renderer_begin_frame(RendererState* renderer, RendererColor clear_color)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    float clear_rgba[] = {
        clear_color.red,
        clear_color.green,
        clear_color.blue,
        clear_color.alpha,
    };

    directx11_read_gpu_timers(directx11);

    Directx11GpuTimer* timer = &directx11->gpu_timers[directx11->gpu_timer_frame];
    if (!timer->pending)
    {
        directx11->context->Begin(timer->disjoint);
        directx11->context->End(timer->start);
    }

    directx11_bind_pipeline(directx11);
    directx11->context->ClearRenderTargetView(directx11->render_target, clear_rgba);
}

void renderer_draw_rect(RendererState* renderer, RendererRect rect, RendererColor color)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    uint32_t slot = 0;
    Directx11Vertex* corners = directx11_reserve_quad(directx11,
                                                      directx11->white_texture.value,
                                                      &slot);
    if (!corners)
    {
        return;
    }

    uint32_t packed = directx11_pack_color(color);
    float right = rect.x + rect.width;
    float bottom = rect.y + rect.height;

    corners[0] = { rect.x, rect.y, 0.0f, 0.0f, packed, slot };
    corners[1] = { right, rect.y, 1.0f, 0.0f, packed, slot };
    corners[2] = { right, bottom, 1.0f, 1.0f, packed, slot };
    corners[3] = { rect.x, bottom, 0.0f, 1.0f, packed, slot };
}

void renderer_draw_triangle(RendererState* renderer,
                            const RendererPoint* points,
                            const RendererColor* colors)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    uint32_t slot = 0;
    Directx11Vertex* corners = directx11_reserve_quad(directx11,
                                                      directx11->white_texture.value,
                                                      &slot);
    if (!corners)
    {
        return;
    }

    uint32_t packed_last = directx11_pack_color(colors[2]);

    // A quad whose last two corners are the same point: the second triangle has no area.
    corners[0] = { points[0].x, points[0].y, 0.0f, 0.0f, directx11_pack_color(colors[0]), slot };
    corners[1] = { points[1].x, points[1].y, 0.0f, 0.0f, directx11_pack_color(colors[1]), slot };
    corners[2] = { points[2].x, points[2].y, 0.0f, 0.0f, packed_last, slot };
    corners[3] = { points[2].x, points[2].y, 0.0f, 0.0f, packed_last, slot };
}

RendererTextureHandle renderer_create_texture(RendererState* renderer,
                                              const RendererTextureDescription& description)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (description.width <= 0 || description.height <= 0 || !description.rgba_pixels)
    {
        log_error("Texture description is empty");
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

    // Reuse a freed slot before growing the table.
    uint32_t slot = 0;
    while (slot < directx11->texture_count && directx11->textures[slot].view)
    {
        slot += 1;
    }

    if (slot >= DIRECTX11_MAX_TEXTURES)
    {
        log_error("DirectX texture table is full (%u textures)", DIRECTX11_MAX_TEXTURES);
        return {};
    }

    Directx11Texture* texture = directx11->textures + slot;
    HRESULT result = directx11->device->CreateTexture2D(&texture_description,
                                                        &initial_data,
                                                        &texture->texture);
    if (!directx11_check_result(directx11, result, "CreateTexture2D"))
    {
        return {};
    }

    result = directx11->device->CreateShaderResourceView(texture->texture,
                                                         nullptr,
                                                         &texture->view);
    if (!directx11_check_result(directx11, result, "CreateShaderResourceView"))
    {
        directx11_release((IUnknown**)&texture->texture);
        return {};
    }

    texture->width = description.width;
    texture->height = description.height;
    if (slot == directx11->texture_count)
    {
        directx11->texture_count += 1;
    }

    RendererTextureHandle handle = {};
    handle.value = (texture->generation << TEXTURE_GENERATION_SHIFT) | (slot + 1);
    return handle;
}

void renderer_destroy_texture(RendererState* renderer, RendererTextureHandle texture)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    Directx11Texture* entry = directx11_find_texture(directx11, texture);
    if (!entry)
    {
        return;
    }

    // The open batch may still draw with it.
    for (uint32_t slot = 0; slot < directx11->batch_texture_count; ++slot)
    {
        if (directx11->batch_textures[slot] == texture.value)
        {
            directx11_flush(directx11);
            break;
        }
    }

    directx11_release((IUnknown**)&entry->view);
    directx11_release((IUnknown**)&entry->texture);
    entry->generation = (entry->generation + 1) & TEXTURE_GENERATION_MASK;
}

void renderer_draw_texture(RendererState* renderer,
                           RendererTextureHandle texture,
                           RendererRect rect)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    const Directx11Texture* entry = directx11_find_texture(directx11, texture);
    if (!entry)
    {
        return;
    }

    RendererRect source = { 0.0f, 0.0f, (float)entry->width, (float)entry->height };
    RendererColor white = { 1.0f, 1.0f, 1.0f, 1.0f };
    renderer_draw_texture_region(renderer, texture, rect, source, white);
}

void renderer_draw_texture_region(RendererState* renderer,
                                  RendererTextureHandle texture,
                                  RendererRect rect,
                                  RendererRect source,
                                  RendererColor color)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    const Directx11Texture* entry = directx11_find_texture(directx11, texture);
    if (!entry)
    {
        return;
    }

    float inverse_width = 1.0f / (float)entry->width;
    float inverse_height = 1.0f / (float)entry->height;

    float u_left = source.x * inverse_width;
    float u_right = (source.x + source.width) * inverse_width;
    float v_top = source.y * inverse_height;
    float v_bottom = (source.y + source.height) * inverse_height;

    uint32_t slot = 0;
    Directx11Vertex* corners = directx11_reserve_quad(directx11, texture.value, &slot);
    if (!corners)
    {
        return;
    }

    uint32_t packed = directx11_pack_color(color);
    float right = rect.x + rect.width;
    float bottom = rect.y + rect.height;

    corners[0] = { rect.x, rect.y, u_left, v_top, packed, slot };
    corners[1] = { right, rect.y, u_right, v_top, packed, slot };
    corners[2] = { right, bottom, u_right, v_bottom, packed, slot };
    corners[3] = { rect.x, bottom, u_left, v_bottom, packed, slot };
}

void renderer_end_frame(RendererState* renderer)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    directx11_flush(directx11);

    // A timer still waiting for an old result is skipped this frame rather than reused.
    Directx11GpuTimer* timer = &directx11->gpu_timers[directx11->gpu_timer_frame];
    if (!timer->pending)
    {
        directx11->context->End(timer->end);
        directx11->context->End(timer->disjoint);
        timer->pending = true;
    }
    directx11->gpu_timer_frame = (directx11->gpu_timer_frame + 1) % GPU_TIMER_FRAMES;

    directx11_log_debug_messages(directx11);

    directx11->last_frame_stats = directx11->frame_stats;
    directx11->frame_stats = {};

    if (directx11->device_lost)
    {
        return;
    }

    UINT sync_interval = directx11->vsync ? 1 : 0;
    UINT flags = 0;
    if (!directx11->vsync && directx11->tearing_supported)
    {
        flags = DXGI_PRESENT_ALLOW_TEARING;
    }

    HRESULT result = directx11->swap_chain->Present(sync_interval, flags);
    directx11->presented_since_wait = true;
    directx11_check_result(directx11, result, "IDXGISwapChain::Present");
}

RendererFrameStats renderer_get_frame_stats(const RendererState& renderer)
{
    const Directx11State* directx11 = (const Directx11State*)renderer.backend;
    return directx11->last_frame_stats;
}

RendererGpuTime renderer_get_gpu_time(const RendererState& renderer)
{
    const Directx11State* directx11 = (const Directx11State*)renderer.backend;
    return directx11->gpu_time;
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

// On laptops with two GPUs the default adapter is usually the slower integrated one. Returns the
// adapter Windows ranks fastest, or nullptr to let D3D pick the default.
static IDXGIAdapter1* directx11_find_fast_adapter()
{
    IDXGIFactory6* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory6), (void**)&factory)))
    {
        return nullptr;
    }

    IDXGIAdapter1* adapter = nullptr;
    HRESULT result = factory->EnumAdapterByGpuPreference(0,
                                                         DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                         __uuidof(IDXGIAdapter1),
                                                         (void**)&adapter);
    factory->Release();

    if (FAILED(result))
    {
        return nullptr;
    }

    return adapter;
}

static bool directx11_create_device(Directx11State* directx11)
{
    UINT flags = 0;
#ifndef NDEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    // With an explicit adapter the driver type must be UNKNOWN.
    IDXGIAdapter1* adapter = directx11_find_fast_adapter();
    D3D_DRIVER_TYPE driver_type = adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;

    HRESULT result = D3D11CreateDevice(adapter,
                                       driver_type,
                                       nullptr,
                                       flags,
                                       FEATURE_LEVELS,
                                       ARRAYSIZE(FEATURE_LEVELS),
                                       D3D11_SDK_VERSION,
                                       &directx11->device,
                                       nullptr,
                                       &directx11->context);

    // The debug layer is only there when the Graphics Tools feature is installed.
    if (result == DXGI_ERROR_SDK_COMPONENT_MISSING && (flags & D3D11_CREATE_DEVICE_DEBUG))
    {
        log_warning("D3D11 debug layer is not installed; creating the device without it");
        flags &= ~(UINT)D3D11_CREATE_DEVICE_DEBUG;
        result = D3D11CreateDevice(adapter,
                                   driver_type,
                                   nullptr,
                                   flags,
                                   FEATURE_LEVELS,
                                   ARRAYSIZE(FEATURE_LEVELS),
                                   D3D11_SDK_VERSION,
                                   &directx11->device,
                                   nullptr,
                                   &directx11->context);
    }

    if (SUCCEEDED(result) && (flags & D3D11_CREATE_DEVICE_DEBUG))
    {
        directx11->device->QueryInterface(__uuidof(ID3D11InfoQueue),
                                          (void**)&directx11->info_queue);
    }

    if (adapter)
    {
        DXGI_ADAPTER_DESC1 adapter_description = {};
        char name[ADAPTER_NAME_LENGTH] = {};
        if (SUCCEEDED(adapter->GetDesc1(&adapter_description)) &&
            WideCharToMultiByte(CP_UTF8, 0, adapter_description.Description, -1,
                                name, ADAPTER_NAME_LENGTH, nullptr, nullptr) > 0)
        {
            log_info("GPU: %s", name);
        }

        adapter->Release();
    }

    return directx11_check_result(directx11, result, "D3D11CreateDevice");
}

static bool directx11_create_swap_chain(Directx11State* directx11, HWND window)
{
    IDXGIDevice* dxgi_device = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory = nullptr;
    IDXGISwapChain1* swap_chain = nullptr;

    HRESULT result = directx11->device->QueryInterface(__uuidof(IDXGIDevice),
                                                       (void**)&dxgi_device);
    if (SUCCEEDED(result))
    {
        result = dxgi_device->GetAdapter(&adapter);
    }

    if (SUCCEEDED(result))
    {
        result = adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
    }

    if (SUCCEEDED(result))
    {
        IDXGIFactory5* factory5 = nullptr;
        if (SUCCEEDED(factory->QueryInterface(__uuidof(IDXGIFactory5), (void**)&factory5)))
        {
            BOOL allow_tearing = FALSE;
            HRESULT check = factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                                          &allow_tearing,
                                                          sizeof(allow_tearing));
            directx11->tearing_supported = SUCCEEDED(check) && allow_tearing;
            factory5->Release();
        }

        DXGI_SWAP_CHAIN_DESC1 swap_chain_description = {};
        swap_chain_description.Width = (UINT)directx11->width;
        swap_chain_description.Height = (UINT)directx11->height;
        swap_chain_description.Format = BACK_BUFFER_FORMAT;
        swap_chain_description.SampleDesc.Count = 1;
        swap_chain_description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swap_chain_description.BufferCount = SWAP_CHAIN_BUFFER_COUNT;
        swap_chain_description.Scaling = DXGI_SCALING_STRETCH;
        swap_chain_description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

        directx11->swap_chain_flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        if (directx11->tearing_supported)
        {
            directx11->swap_chain_flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        }

        swap_chain_description.Flags = directx11->swap_chain_flags;
        result = factory->CreateSwapChainForHwnd(directx11->device,
                                                 window,
                                                 &swap_chain_description,
                                                 nullptr,
                                                 nullptr,
                                                 &swap_chain);
    }

    if (SUCCEEDED(result))
    {
        result = swap_chain->QueryInterface(__uuidof(IDXGISwapChain2),
                                            (void**)&directx11->swap_chain);
    }

    if (SUCCEEDED(result))
    {
        result = directx11->swap_chain->SetMaximumFrameLatency(MAX_FRAME_LATENCY);
    }

    if (SUCCEEDED(result))
    {
        directx11->frame_latency_waitable = directx11->swap_chain->GetFrameLatencyWaitableObject();
    }

    if (SUCCEEDED(result))
    {
        // The engine handles fullscreen itself; Alt+Enter must not switch modes behind its back.
        factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    }

    directx11_release((IUnknown**)&swap_chain);
    directx11_release((IUnknown**)&factory);
    directx11_release((IUnknown**)&adapter);
    directx11_release((IUnknown**)&dxgi_device);

    return directx11_check_result(directx11, result, "Creating the swap chain");
}

static bool directx11_create_render_target(Directx11State* directx11)
{
    ID3D11Texture2D* back_buffer = nullptr;
    HRESULT result = directx11->swap_chain->GetBuffer(0,
                                                      __uuidof(ID3D11Texture2D),
                                                      (void**)&back_buffer);
    if (!directx11_check_result(directx11, result, "IDXGISwapChain::GetBuffer"))
    {
        return false;
    }

    result = directx11->device->CreateRenderTargetView(back_buffer,
                                                       nullptr,
                                                       &directx11->render_target);
    back_buffer->Release();

    return directx11_check_result(directx11, result, "CreateRenderTargetView");
}

static bool directx11_compile_shader(const char* entry, const char* target, ID3DBlob** blob)
{
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#ifndef NDEBUG
    flags |= D3DCOMPILE_DEBUG;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    ID3DBlob* errors = nullptr;
    HRESULT result = D3DCompile(SHADER_SOURCE, strlen(SHADER_SOURCE), "renderer", nullptr,
                                nullptr, entry, target, flags, 0, blob, &errors);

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

static bool directx11_create_shaders(Directx11State* directx11)
{
    ID3DBlob* vertex_blob = nullptr;
    ID3DBlob* pixel_blob = nullptr;

    if (!directx11_compile_shader("vs_main", "vs_5_0", &vertex_blob))
    {
        return false;
    }

    if (!directx11_compile_shader("ps_main", "ps_5_0", &pixel_blob))
    {
        vertex_blob->Release();
        return false;
    }

    const void* vertex_code = vertex_blob->GetBufferPointer();
    SIZE_T vertex_code_size = vertex_blob->GetBufferSize();

    HRESULT result = directx11->device->CreateVertexShader(vertex_code,
                                                           vertex_code_size,
                                                           nullptr,
                                                           &directx11->vertex_shader);
    if (SUCCEEDED(result))
    {
        result = directx11->device->CreatePixelShader(pixel_blob->GetBufferPointer(),
                                                      pixel_blob->GetBufferSize(),
                                                      nullptr,
                                                      &directx11->pixel_shader);
    }

    if (SUCCEEDED(result))
    {
        result = directx11->device->CreateInputLayout(INPUT_ELEMENTS,
                                                      ARRAYSIZE(INPUT_ELEMENTS),
                                                      vertex_code,
                                                      vertex_code_size,
                                                      &directx11->input_layout);
    }

    vertex_blob->Release();
    pixel_blob->Release();

    return directx11_check_result(directx11, result, "Creating shaders and input layout");
}

static bool directx11_create_states(Directx11State* directx11)
{
    D3D11_SAMPLER_DESC sampler_description = {};
    sampler_description.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampler_description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_description.MaxLOD = D3D11_FLOAT32_MAX;

    HRESULT result = directx11->device->CreateSamplerState(&sampler_description,
                                                           &directx11->sampler);
    if (!directx11_check_result(directx11, result, "CreateSamplerState"))
    {
        return false;
    }

    // Straight alpha blending: source color weighted by its alpha over the destination.
    D3D11_BLEND_DESC blend_description = {};
    D3D11_RENDER_TARGET_BLEND_DESC& target = blend_description.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    result = directx11->device->CreateBlendState(&blend_description, &directx11->blend_state);
    if (!directx11_check_result(directx11, result, "CreateBlendState"))
    {
        return false;
    }

    // 2D shapes come in either winding, so nothing is culled.
    D3D11_RASTERIZER_DESC rasterizer_description = {};
    rasterizer_description.FillMode = D3D11_FILL_SOLID;
    rasterizer_description.CullMode = D3D11_CULL_NONE;
    rasterizer_description.DepthClipEnable = TRUE;

    result = directx11->device->CreateRasterizerState(&rasterizer_description,
                                                      &directx11->rasterizer_state);
    return directx11_check_result(directx11, result, "CreateRasterizerState");
}

static bool directx11_create_buffers(Directx11State* directx11)
{
    D3D11_BUFFER_DESC vertex_description = {};
    vertex_description.ByteWidth = sizeof(Directx11Vertex) * VERTICES_PER_QUAD * VERTEX_RING_QUADS;
    vertex_description.Usage = D3D11_USAGE_DYNAMIC;
    vertex_description.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vertex_description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    HRESULT result = directx11->device->CreateBuffer(&vertex_description,
                                                     nullptr,
                                                     &directx11->vertex_buffer);
    if (!directx11_check_result(directx11, result, "Creating the vertex buffer"))
    {
        return false;
    }

    // Each quad is two triangles over its 4 corners: 0-1-2 and 0-2-3.
    for (uint32_t quad = 0; quad < BATCH_MAX_QUADS; ++quad)
    {
        uint16_t first = (uint16_t)(quad * VERTICES_PER_QUAD);
        uint16_t* indices = quad_indices + quad * INDICES_PER_QUAD;
        indices[0] = first;
        indices[1] = (uint16_t)(first + 1);
        indices[2] = (uint16_t)(first + 2);
        indices[3] = first;
        indices[4] = (uint16_t)(first + 2);
        indices[5] = (uint16_t)(first + 3);
    }

    D3D11_BUFFER_DESC index_description = {};
    index_description.ByteWidth = sizeof(quad_indices);
    index_description.Usage = D3D11_USAGE_IMMUTABLE;
    index_description.BindFlags = D3D11_BIND_INDEX_BUFFER;

    D3D11_SUBRESOURCE_DATA index_data = {};
    index_data.pSysMem = quad_indices;

    result = directx11->device->CreateBuffer(&index_description,
                                             &index_data,
                                             &directx11->index_buffer);
    if (!directx11_check_result(directx11, result, "Creating the index buffer"))
    {
        return false;
    }

    D3D11_BUFFER_DESC constant_description = {};
    constant_description.ByteWidth = sizeof(Directx11FrameConstants);
    constant_description.Usage = D3D11_USAGE_DEFAULT;
    constant_description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

    result = directx11->device->CreateBuffer(&constant_description,
                                             nullptr,
                                             &directx11->constant_buffer);
    return directx11_check_result(directx11, result, "Creating the constant buffer");
}

static void directx11_update_frame_constants(Directx11State* directx11)
{
    Directx11FrameConstants constants = {};
    constants.pixels_to_device_x = 2.0f / (float)directx11->width;
    constants.pixels_to_device_y = 2.0f / (float)directx11->height;
    directx11->context->UpdateSubresource(directx11->constant_buffer, 0, nullptr,
                                          &constants, 0, 0);
}

// Logs and clears the D3D debug layer's messages: errors and corruption as errors, warnings as
// warnings. Does nothing without the debug layer.
static void directx11_log_debug_messages(Directx11State* directx11)
{
    ID3D11InfoQueue* queue = directx11->info_queue;
    if (!queue)
    {
        return;
    }

    UINT64 count = queue->GetNumStoredMessages();
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T size = 0;
        if (FAILED(queue->GetMessage(index, nullptr, &size)) || size > DEBUG_MESSAGE_MAX_SIZE)
        {
            continue;
        }

        // D3D11_MESSAGE is followed by its text, so it is read into a raw buffer. 8-byte words
        // keep it aligned for the struct's pointers.
        uint64_t buffer[DEBUG_MESSAGE_MAX_SIZE / sizeof(uint64_t)];
        D3D11_MESSAGE* message = (D3D11_MESSAGE*)buffer;
        if (FAILED(queue->GetMessage(index, message, &size)))
        {
            continue;
        }

        switch (message->Severity)
        {
            case D3D11_MESSAGE_SEVERITY_CORRUPTION:
            case D3D11_MESSAGE_SEVERITY_ERROR:
                log_error("D3D11: %.*s", (int)message->DescriptionByteLength,
                          message->pDescription);
                break;

            case D3D11_MESSAGE_SEVERITY_WARNING:
                log_warning("D3D11: %.*s", (int)message->DescriptionByteLength,
                            message->pDescription);
                break;

            case D3D11_MESSAGE_SEVERITY_INFO:
            case D3D11_MESSAGE_SEVERITY_MESSAGE:
                break;
        }
    }

    queue->ClearStoredMessages();
}

static bool directx11_create_gpu_timers(Directx11State* directx11)
{
    D3D11_QUERY_DESC disjoint_description = {};
    disjoint_description.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    D3D11_QUERY_DESC timestamp_description = {};
    timestamp_description.Query = D3D11_QUERY_TIMESTAMP;

    for (Directx11GpuTimer& timer : directx11->gpu_timers)
    {
        HRESULT result = directx11->device->CreateQuery(&disjoint_description, &timer.disjoint);
        if (SUCCEEDED(result))
        {
            result = directx11->device->CreateQuery(&timestamp_description, &timer.start);
        }

        if (SUCCEEDED(result))
        {
            result = directx11->device->CreateQuery(&timestamp_description, &timer.end);
        }

        if (!directx11_check_result(directx11, result, "Creating GPU timer queries"))
        {
            return false;
        }
    }

    return true;
}

// Reads every finished GPU timer without waiting; the newest result becomes gpu_time.
static void directx11_read_gpu_timers(Directx11State* directx11)
{
    ID3D11DeviceContext* context = directx11->context;

    for (uint32_t offset = 1; offset <= GPU_TIMER_FRAMES; ++offset)
    {
        // Oldest first, so the newest finished frame is read last.
        uint32_t index = (directx11->gpu_timer_frame + offset) % GPU_TIMER_FRAMES;
        Directx11GpuTimer* timer = &directx11->gpu_timers[index];
        if (!timer->pending)
        {
            continue;
        }

        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
        UINT64 start = 0;
        UINT64 end = 0;
        UINT flags = D3D11_ASYNC_GETDATA_DONOTFLUSH;

        if (context->GetData(timer->disjoint, &disjoint, sizeof(disjoint), flags) != S_OK ||
            context->GetData(timer->start, &start, sizeof(start), flags) != S_OK ||
            context->GetData(timer->end, &end, sizeof(end), flags) != S_OK)
        {
            continue;
        }

        timer->pending = false;

        // A disjoint frame (the GPU clock changed mid-frame) has meaningless timestamps.
        if (disjoint.Disjoint || disjoint.Frequency == 0 || end < start)
        {
            continue;
        }

        double seconds = (double)(end - start) / (double)disjoint.Frequency;
        directx11->gpu_time.available = true;
        directx11->gpu_time.milliseconds = seconds * MILLISECONDS_PER_SECOND;
    }
}

// The context is only used by this renderer, so the whole pipeline is bound once per frame and
// only textures and vertices change between draws.
static void directx11_bind_pipeline(Directx11State* directx11)
{
    ID3D11DeviceContext* context = directx11->context;
    UINT stride = sizeof(Directx11Vertex);
    UINT offset = 0;

    D3D11_VIEWPORT viewport = {};
    viewport.Width = (float)directx11->width;
    viewport.Height = (float)directx11->height;
    viewport.MaxDepth = 1.0f;

    context->IASetInputLayout(directx11->input_layout);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetVertexBuffers(0, 1, &directx11->vertex_buffer, &stride, &offset);
    context->IASetIndexBuffer(directx11->index_buffer, DXGI_FORMAT_R16_UINT, 0);
    context->VSSetShader(directx11->vertex_shader, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &directx11->constant_buffer);
    context->PSSetShader(directx11->pixel_shader, nullptr, 0);
    context->PSSetSamplers(0, 1, &directx11->sampler);
    context->RSSetState(directx11->rasterizer_state);
    context->RSSetViewports(1, &viewport);
    context->OMSetBlendState(directx11->blend_state, nullptr, ALL_SAMPLES);
    context->OMSetRenderTargets(1, &directx11->render_target, nullptr);
}

// Returns the live texture a handle refers to, or nullptr for 0, a destroyed texture or garbage.
static Directx11Texture* directx11_find_texture(Directx11State* directx11,
                                                RendererTextureHandle texture)
{
    uint32_t slot_plus_one = texture.value & TEXTURE_SLOT_MASK;
    uint32_t generation = texture.value >> TEXTURE_GENERATION_SHIFT;

    if (slot_plus_one == 0 || slot_plus_one > directx11->texture_count)
    {
        return nullptr;
    }

    Directx11Texture* entry = directx11->textures + (slot_plus_one - 1);
    if (!entry->view || entry->generation != generation)
    {
        return nullptr;
    }

    return entry;
}

// Returns the batch slot holding the texture, adding it (and flushing first if all slots are
// taken).
static uint32_t directx11_texture_slot(Directx11State* directx11, uint32_t texture_value)
{
    for (uint32_t slot = 0; slot < directx11->batch_texture_count; ++slot)
    {
        if (directx11->batch_textures[slot] == texture_value)
        {
            return slot;
        }
    }

    if (directx11->batch_texture_count == BATCH_TEXTURE_SLOTS)
    {
        directx11_flush(directx11);
    }

    uint32_t slot = directx11->batch_texture_count;
    directx11->batch_textures[slot] = texture_value;
    directx11->batch_texture_count += 1;
    return slot;
}

// Maps the next free part of the vertex ring for a new batch. Returns false on failure.
static bool directx11_open_batch(Directx11State* directx11)
{
    if (directx11->device_lost)
    {
        return false;
    }

    D3D11_MAP map_type = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (directx11->vertex_ring_quad_offset + BATCH_MAX_QUADS > VERTEX_RING_QUADS)
    {
        directx11->vertex_ring_quad_offset = 0;
        map_type = D3D11_MAP_WRITE_DISCARD;
    }

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT result = directx11->context->Map(directx11->vertex_buffer, 0, map_type, 0, &mapped);
    if (!directx11_check_result(directx11, result, "Mapping the vertex buffer"))
    {
        return false;
    }

    uint32_t first_vertex = directx11->vertex_ring_quad_offset * VERTICES_PER_QUAD;
    directx11->batch_vertices = (Directx11Vertex*)mapped.pData + first_vertex;
    return true;
}

// Returns space for one quad's 4 vertices in the open batch, opening or flushing batches as
// needed, and the texture slot to write into them. Returns nullptr if the GPU can't take it.
static Directx11Vertex* directx11_reserve_quad(Directx11State* directx11,
                                               uint32_t texture_value,
                                               uint32_t* slot)
{
    if (directx11->batch_quad_count == BATCH_MAX_QUADS)
    {
        directx11_flush(directx11);
    }

    *slot = directx11_texture_slot(directx11, texture_value);

    if (!directx11->batch_vertices && !directx11_open_batch(directx11))
    {
        return nullptr;
    }

    Directx11Vertex* corners = directx11->batch_vertices +
                               directx11->batch_quad_count * VERTICES_PER_QUAD;
    directx11->batch_quad_count += 1;
    return corners;
}

static void directx11_flush(Directx11State* directx11)
{
    uint32_t quad_count = directx11->batch_quad_count;
    uint32_t texture_count = directx11->batch_texture_count;
    bool was_open = directx11->batch_vertices != nullptr;

    directx11->batch_vertices = nullptr;
    directx11->batch_quad_count = 0;
    directx11->batch_texture_count = 0;

    if (!was_open)
    {
        return;
    }

    directx11->context->Unmap(directx11->vertex_buffer, 0);

    if (quad_count == 0)
    {
        return;
    }

    ID3D11ShaderResourceView* views[BATCH_TEXTURE_SLOTS] = {};
    for (uint32_t slot = 0; slot < texture_count; ++slot)
    {
        RendererTextureHandle texture = { directx11->batch_textures[slot] };
        const Directx11Texture* entry = directx11_find_texture(directx11, texture);
        if (entry)
        {
            views[slot] = entry->view;
        }
    }

    uint32_t first_vertex = directx11->vertex_ring_quad_offset * VERTICES_PER_QUAD;
    directx11->context->PSSetShaderResources(0, BATCH_TEXTURE_SLOTS, views);
    directx11->context->DrawIndexed(quad_count * INDICES_PER_QUAD, 0, (INT)first_vertex);

    directx11->vertex_ring_quad_offset += quad_count;
    directx11->frame_stats.quads += quad_count;
    directx11->frame_stats.draw_calls += 1;
}

// Packs a color into RGBA bytes, red in the lowest byte, matching DXGI_FORMAT_R8G8B8A8_UNORM.
static uint32_t directx11_pack_color(RendererColor color)
{
    return directx11_pack_channel(color.red) |
           (directx11_pack_channel(color.green) << 8) |
           (directx11_pack_channel(color.blue) << 16) |
           (directx11_pack_channel(color.alpha) << 24);
}

// Converts a 0-1 channel to a rounded byte, clamping values outside the range.
static uint32_t directx11_pack_channel(float value)
{
    float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    return (uint32_t)(clamped * COLOR_CHANNEL_MAX + 0.5f);
}

// Logs a failed result. A removed device is logged once and stops all further GPU work.
static bool directx11_check_result(Directx11State* directx11, HRESULT result, const char* action)
{
    if (SUCCEEDED(result))
    {
        return true;
    }

    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET)
    {
        if (!directx11->device_lost)
        {
            HRESULT reason = directx11->device->GetDeviceRemovedReason();
            log_error("%s failed: the GPU device was lost (reason 0x%08lx)",
                      action, (unsigned long)reason);
        }

        directx11->device_lost = true;
        return false;
    }

    log_error("%s failed (0x%08lx)", action, (unsigned long)result);
    return false;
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
    if (directx11->context)
    {
        directx11->context->ClearState();
    }

    for (uint32_t index = directx11->texture_count; index > 0; --index)
    {
        directx11_release((IUnknown**)&directx11->textures[index - 1].view);
        directx11_release((IUnknown**)&directx11->textures[index - 1].texture);
    }

    directx11_log_debug_messages(directx11);
    directx11_release((IUnknown**)&directx11->info_queue);

    for (Directx11GpuTimer& timer : directx11->gpu_timers)
    {
        directx11_release((IUnknown**)&timer.end);
        directx11_release((IUnknown**)&timer.start);
        directx11_release((IUnknown**)&timer.disjoint);
    }

    directx11_release((IUnknown**)&directx11->constant_buffer);
    directx11_release((IUnknown**)&directx11->index_buffer);
    directx11_release((IUnknown**)&directx11->vertex_buffer);
    directx11_release((IUnknown**)&directx11->rasterizer_state);
    directx11_release((IUnknown**)&directx11->blend_state);
    directx11_release((IUnknown**)&directx11->sampler);
    directx11_release((IUnknown**)&directx11->input_layout);
    directx11_release((IUnknown**)&directx11->pixel_shader);
    directx11_release((IUnknown**)&directx11->vertex_shader);
    directx11_release((IUnknown**)&directx11->render_target);
    if (directx11->frame_latency_waitable)
    {
        CloseHandle(directx11->frame_latency_waitable);
    }

    directx11_release((IUnknown**)&directx11->swap_chain);
    directx11_release((IUnknown**)&directx11->context);
    directx11_release((IUnknown**)&directx11->device);

    *directx11 = {};
}
