#include "renderer/renderer.hpp"

#include "core/log.hpp"
#include "renderer/camera.hpp"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// One quad batcher: every draw call writes a quad (4 vertices) straight into the mapped GPU
// vertex buffer. The batch is unmapped and drawn with one DrawIndexed when it is full, when a
// ninth texture is needed, or at the end of the frame. Up to BATCH_TEXTURE_SLOTS textures are
// bound at once and each vertex says which one it samples, so mixing sprites, text and
// rectangles doesn't split batches. Untextured shapes sample a 1x1 white texture.

constexpr uint32_t DIRECTX11_MAX_TEXTURES = 256;

// Shader slot 0 is the default shader; handle value 0 means it.
constexpr uint32_t DIRECTX11_MAX_SHADERS = 64;
constexpr uint32_t DEFAULT_SHADER_SLOT = 0;

// The header and a shader's source are joined in one buffer to compile.
constexpr uint32_t SHADER_SOURCE_MAX = 65536;
constexpr uint32_t SHADER_LINE_DIRECTIVE_MAX = 192;

// A texture handle's value is (generation << HANDLE_GENERATION_SHIFT) | (slot + 1).
// A shader handle's value is (generation << HANDLE_GENERATION_SHIFT) | slot, slot 0 being the
// default shader.
constexpr uint32_t HANDLE_GENERATION_SHIFT = 16;
constexpr uint32_t HANDLE_SLOT_MASK = (1u << HANDLE_GENERATION_SHIFT) - 1;
constexpr uint32_t HANDLE_GENERATION_MASK = 0xffff;
static_assert(DIRECTX11_MAX_TEXTURES < HANDLE_SLOT_MASK, "texture slots must fit the handle");
static_assert(DIRECTX11_MAX_SHADERS < HANDLE_SLOT_MASK, "shader slots must fit the handle");
// The shader header declares textures[8] and switches over 8 slots; change both together.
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
constexpr uint32_t GREEN_SHIFT = 8;
constexpr uint32_t BLUE_SHIFT = 16;
constexpr uint32_t ALPHA_SHIFT = 24;

// Device coordinates run from -1 to 1 across the screen.
constexpr float DEVICE_SPAN = 2.0f;
constexpr float HALF = 0.5f;

// The bars around a fixed game resolution that doesn't fill the window.
constexpr float LETTERBOX_COLOR[] = { 0.0f, 0.0f, 0.0f, 1.0f };
constexpr float TRANSPARENT_COLOR[] = { 0.0f, 0.0f, 0.0f, 0.0f };
constexpr int ADAPTER_NAME_LENGTH = 128;

// GPU timestamps are read back a few frames later, so each frame in flight has its own queries.
constexpr uint32_t GPU_TIMER_FRAMES = 4;
constexpr double MILLISECONDS_PER_SECOND = 1000.0;
constexpr SIZE_T DEBUG_MESSAGE_MAX_SIZE = 4096;
constexpr uint32_t WHITE_PIXEL = 0xffffffff;
constexpr UINT ALL_SAMPLES = 0xffffffff;

// The header declares parameters as float4 parameters[4]: 64 bytes, a multiple of 16 as constant
// buffers require.
static_assert(sizeof(RendererShaderParameters) == 64, "shader parameters must match the header");

// Put in front of every shader. Pixel shaders only add ps_main.
constexpr const char* SHADER_HEADER =
    "cbuffer View : register(b0)\n"
    "{\n"
    "    float2 view_scale;\n"
    "    float2 view_offset;\n"
    "    float2 pixels_to_device;\n"
    "    float2 screen_size;\n"
    "    float multiply_blend;\n"
    "    float3 view_unused;\n"
    "};\n"
    "\n"
    "cbuffer ShaderParameters : register(b1)\n"
    "{\n"
    "    float4 parameters[4];\n"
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
    "    float2 pixel = input.position * view_scale + view_offset;\n"
    "    output.position = float4(pixel.x * pixels_to_device.x - 1.0f,\n"
    "                             1.0f - pixel.y * pixels_to_device.y,\n"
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
    "}\n";

// Put after every pixel shader. The real entry point calls the shader's ps_main, then adjusts the
// color for MULTIPLY blending: the GPU's multiply ignores alpha, so see-through pixels are turned
// into white (multiplying by white changes nothing).
constexpr const char* SHADER_FOOTER =
    "\n"
    "#line 1 \"pizzabox shader footer\"\n"
    "float4 pizzabox_pixel(PsIn input) : SV_TARGET\n"
    "{\n"
    "    float4 color = ps_main(input);\n"
    "    if (multiply_blend != 0.0f)\n"
    "    {\n"
    "        color.rgb = lerp(float3(1.0f, 1.0f, 1.0f), color.rgb, color.a);\n"
    "        color.a = 1.0f;\n"
    "    }\n"
    "    return color;\n"
    "}\n";

constexpr const char* PIXEL_ENTRY_POINT = "pizzabox_pixel";

constexpr const char* DEFAULT_PIXEL_SOURCE =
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

// How positions map to the render target, set per batch: pixel = position * scale + offset, then
// pixels to device coordinates. Screen space is scale 1, offset 0; a camera sets both.
struct Directx11View
{
    float scale_x;
    float scale_y;
    float offset_x;
    float offset_y;
    float pixels_to_device_x;
    float pixels_to_device_y;
    float target_width;
    float target_height;

    // 1 while the batch uses MULTIPLY blending, read by the shader footer.
    float multiply_blend;
    float unused[3];
};

// A shader slot; the generation works like a texture's.
struct Directx11Shader
{
    ID3D11PixelShader* shader;
    uint32_t generation;
};

// A texture slot. The generation counts how often the slot was reused, so handles to an older
// texture in the same slot are rejected.
struct Directx11Texture
{
    ID3D11Texture2D* texture;
    ID3D11ShaderResourceView* view;

    // Set for render targets, which can be drawn into.
    ID3D11RenderTargetView* target_view;
    int32_t width;
    int32_t height;
    uint32_t generation;
};

struct Directx11BlendFactors
{
    D3D11_BLEND source;
    D3D11_BLEND destination;
    D3D11_BLEND source_alpha;
    D3D11_BLEND destination_alpha;
};

constexpr uint32_t BLEND_MODE_COUNT = (uint32_t)RendererBlendMode::PREMULTIPLIED_ALPHA + 1;

// Indexed by RendererBlendMode. Color: result = source * source factor + behind * destination
// factor. The alpha channel only matters for render targets that are drawn again later.
constexpr Directx11BlendFactors BLEND_FACTORS[BLEND_MODE_COUNT] = {
    // ALPHA: color over what's behind, by alpha.
    { D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA,
      D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA },
    // ADDITIVE: what's behind plus color times alpha; alpha is left as it was.
    { D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_ONE },
    // MULTIPLY: what's behind times color. The shader footer has already blended color toward
    // white by alpha, so see-through pixels change nothing.
    { D3D11_BLEND_ZERO, D3D11_BLEND_SRC_COLOR, D3D11_BLEND_ZERO, D3D11_BLEND_ONE },
    // PREMULTIPLIED_ALPHA: color already carries its alpha, so it is added as it is.
    { D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA },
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
    ID3D11InputLayout* input_layout;
    ID3D11SamplerState* sampler;
    ID3D11BlendState* blend_states[BLEND_MODE_COUNT];
    ID3D11RasterizerState* rasterizer_state;
    ID3D11RasterizerState* scissor_rasterizer_state;
    ID3D11Buffer* vertex_buffer;
    ID3D11Buffer* index_buffer;
    ID3D11Buffer* view_buffer;
    ID3D11Buffer* parameter_buffer;

    // Slots up to shader_count have been used; a slot with no shader is free.
    Directx11Shader shaders[DIRECTX11_MAX_SHADERS];
    uint32_t shader_count;

    // Slots up to texture_count have been used; a slot with no view is free.
    Directx11Texture textures[DIRECTX11_MAX_TEXTURES];
    uint32_t texture_count;
    RendererTextureHandle white_texture;

    // The window (back buffer) size.
    int32_t width;
    int32_t height;
    bool vsync;

    // The game resolution. With a fixed one, frames are drawn into game_texture and scaled up into
    // the back buffer at the end; otherwise it follows the window and frames go straight to the
    // back buffer.
    int32_t game_width;
    int32_t game_height;
    bool has_game_target;
    RendererTextureHandle game_texture;

    // Where draws go: a render target, or handle 0 for the game image; and its size.
    RendererTextureHandle current_target;
    int32_t target_width;
    int32_t target_height;
    bool warned_self_draw;
    bool tearing_supported;
    bool device_lost;

    // Set when mapping the vertex buffer fails; draws are dropped until the next frame instead
    // of retrying (and logging) once per quad.
    bool batch_map_failed;

    // Debug builds only: the debug layer's message queue, drained into the log every frame.
    ID3D11InfoQueue* info_queue;

    // Points into the mapped vertex buffer while a batch is open, otherwise nullptr.
    Directx11Vertex* batch_vertices;
    uint32_t batch_quad_count;
    uint32_t batch_textures[BATCH_TEXTURE_SLOTS];
    uint32_t batch_texture_count;

    // The shader and parameters for quads recorded from now on. Changing either flushes.
    RendererShaderHandle batch_shader;
    RendererShaderParameters batch_parameters;
    RendererShaderParameters uploaded_parameters;
    bool parameters_uploaded;
    Directx11View batch_view;
    Directx11View uploaded_view;
    bool view_uploaded;
    RendererBlendMode batch_blend_mode;

    // The scissor for quads recorded from now on, in render target pixels.
    bool batch_scissor_enabled;
    D3D11_RECT batch_scissor;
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

// The shaders are shader model 5.0, which needs feature level 11_0.
constexpr D3D_FEATURE_LEVEL FEATURE_LEVELS[] = {
    D3D_FEATURE_LEVEL_11_0,
};

// The renderer is single-instance: there is one window and one device.
static Directx11State directx11_state;

// The quad index pattern, filled once at init and uploaded to an immutable index buffer.
static uint16_t quad_indices[BATCH_MAX_INDICES];

// Where the shader header and a shader's source are joined before compiling.
static char shader_build_buffer[SHADER_SOURCE_MAX];

static IDXGIAdapter1* directx11_find_fast_adapter();
static bool directx11_create_device(Directx11State* directx11);
static bool directx11_create_swap_chain(Directx11State* directx11, HWND window);
static bool directx11_create_render_target(Directx11State* directx11);
static bool directx11_compile_shader(const char* source,
                                     uint64_t source_length,
                                     const char* name,
                                     const char* entry,
                                     const char* target,
                                     ID3DBlob** blob);
static bool directx11_create_pixel_shader(Directx11State* directx11,
                                          const char* name,
                                          const char* source,
                                          uint64_t source_length,
                                          ID3D11PixelShader** shader);
static bool directx11_create_shaders(Directx11State* directx11);
static Directx11Shader* directx11_find_shader(Directx11State* directx11,
                                              RendererShaderHandle shader);
static bool directx11_create_states(Directx11State* directx11);
static bool directx11_create_buffers(Directx11State* directx11);
static bool directx11_create_target_texture(Directx11State* directx11,
                                           int32_t width,
                                           int32_t height,
                                           RendererTextureHandle* handle);
static ID3D11RenderTargetView* directx11_current_target_view(Directx11State* directx11);
static Directx11View directx11_screen_view(int32_t target_width, int32_t target_height);
static void directx11_set_view(Directx11State* directx11, const Directx11View& view);
static bool directx11_upload_constants(Directx11State* directx11,
                                       ID3D11Buffer* buffer,
                                       const void* data,
                                       void* uploaded,
                                       bool* is_uploaded,
                                       uint32_t size,
                                       const char* action);
static void directx11_get_game_placement(const Directx11State* directx11,
                                         float* x,
                                         float* y,
                                         float* scale);
static void directx11_draw_game_to_window(Directx11State* directx11);
static void directx11_log_debug_messages(Directx11State* directx11);
static bool directx11_create_gpu_timers(Directx11State* directx11);
static void directx11_read_gpu_timers(Directx11State* directx11);
static void directx11_bind_pipeline(Directx11State* directx11,
                                    ID3D11RenderTargetView* target,
                                    int32_t target_width,
                                    int32_t target_height);
static Directx11Texture* directx11_find_texture(Directx11State* directx11,
                                                RendererTextureHandle texture);
static uint32_t directx11_texture_slot(Directx11State* directx11, uint32_t texture_value);
static bool directx11_open_batch(Directx11State* directx11);
static Directx11Vertex* directx11_reserve_quad(Directx11State* directx11,
                                               uint32_t texture_value,
                                               uint32_t* slot);
static void directx11_flush(Directx11State* directx11);
static uint32_t directx11_pack_color(RendererColor color);
static LONG directx11_clamp_pixel(float value, int32_t size);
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
    directx11->has_game_target = description.game_width > 0 && description.game_height > 0;
    directx11->game_width = description.width;
    directx11->game_height = description.height;
    if (directx11->has_game_target)
    {
        directx11->game_width = description.game_width;
        directx11->game_height = description.game_height;
    }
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
    if (directx11->white_texture.value == 0 ||
        (directx11->has_game_target &&
         !directx11_create_target_texture(directx11, directx11->game_width,
                                          directx11->game_height, &directx11->game_texture)))
    {
        directx11_release_all(directx11);
        renderer->backend = nullptr;
        return false;
    }

    log_info("DirectX 11 renderer initialized: game %dx%d%s, tearing %s",
             directx11->game_width, directx11->game_height,
             directx11->has_game_target ? " (fixed)" : " (window size)",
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
    if (!directx11->has_game_target)
    {
        directx11->game_width = width;
        directx11->game_height = height;
    }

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

    if (!directx11->presented_since_wait || directx11->device_lost)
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
    else if (wait == WAIT_FAILED)
    {
        log_error("Waiting for the swap chain failed (%lu)", GetLastError());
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

    directx11->batch_shader = {};
    directx11->batch_parameters = {};
    directx11->batch_view = directx11_screen_view(directx11->game_width, directx11->game_height);
    directx11->batch_blend_mode = RendererBlendMode::ALPHA;
    directx11->batch_scissor_enabled = false;
    directx11->batch_map_failed = false;
    directx11->current_target = {};
    directx11->target_width = directx11->game_width;
    directx11->target_height = directx11->game_height;
    directx11->warned_self_draw = false;

    ID3D11RenderTargetView* target = directx11_current_target_view(directx11);
    directx11_bind_pipeline(directx11, target, directx11->game_width, directx11->game_height);
    directx11->context->ClearRenderTargetView(target, clear_rgba);
}

void renderer_set_blend_mode(RendererState* renderer, RendererBlendMode mode)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (mode == directx11->batch_blend_mode)
    {
        return;
    }

    directx11_flush(directx11);
    directx11->batch_blend_mode = mode;
    directx11->batch_view.multiply_blend = mode == RendererBlendMode::MULTIPLY ? 1.0f : 0.0f;
}

RendererTextureHandle renderer_create_render_target(RendererState* renderer,
                                                    int32_t width,
                                                    int32_t height)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (width <= 0 || height <= 0)
    {
        log_error("Render target size %dx%d is empty", width, height);
        return {};
    }

    RendererTextureHandle handle = {};
    if (!directx11_create_target_texture(directx11, width, height, &handle))
    {
        return {};
    }

    return handle;
}

void renderer_set_render_target(RendererState* renderer, RendererTextureHandle target)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    int32_t width = directx11->game_width;
    int32_t height = directx11->game_height;
    if (target.value != 0)
    {
        const Directx11Texture* entry = directx11_find_texture(directx11, target);
        if (!entry || !entry->target_view)
        {
            log_error("renderer_set_render_target: not a live render target");
            return;
        }

        width = entry->width;
        height = entry->height;
    }

    directx11_flush(directx11);
    directx11->current_target = target;
    directx11->target_width = width;
    directx11->target_height = height;
    directx11->batch_scissor_enabled = false;

    // A fresh screen-space view for the new size; the blend flag belongs to the blend mode.
    Directx11View view = directx11_screen_view(width, height);
    view.multiply_blend = directx11->batch_view.multiply_blend;
    directx11->batch_view = view;

    directx11_bind_pipeline(directx11, directx11_current_target_view(directx11), width, height);
}

void renderer_clear(RendererState* renderer, RendererColor color)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    float rgba[] = { color.red, color.green, color.blue, color.alpha };

    directx11_flush(directx11);
    directx11->context->ClearRenderTargetView(directx11_current_target_view(directx11), rgba);
}

void renderer_set_scissor(RendererState* renderer, RendererRect rect)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    // Whole pixels, kept inside the game image; an empty or negative rect cuts everything.
    float right = rect.x + rect.width;
    float bottom = rect.y + rect.height;
    D3D11_RECT scissor = {};
    scissor.left = directx11_clamp_pixel(rect.x, directx11->target_width);
    scissor.top = directx11_clamp_pixel(rect.y, directx11->target_height);
    scissor.right = directx11_clamp_pixel(right, directx11->target_width);
    scissor.bottom = directx11_clamp_pixel(bottom, directx11->target_height);
    if (scissor.right < scissor.left)
    {
        scissor.right = scissor.left;
    }

    if (scissor.bottom < scissor.top)
    {
        scissor.bottom = scissor.top;
    }

    bool same = directx11->batch_scissor_enabled &&
                memcmp(&scissor, &directx11->batch_scissor, sizeof(scissor)) == 0;
    if (same)
    {
        return;
    }

    directx11_flush(directx11);
    directx11->batch_scissor_enabled = true;
    directx11->batch_scissor = scissor;
}

void renderer_clear_scissor(RendererState* renderer)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (!directx11->batch_scissor_enabled)
    {
        return;
    }

    directx11_flush(directx11);
    directx11->batch_scissor_enabled = false;
}

void renderer_set_camera(RendererState* renderer, const RendererCamera& camera)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    // The camera is a scale and offset applied in the vertex shader.
    RendererPoint origin = camera_world_to_game(camera, directx11->target_width,
                                                directx11->target_height, RendererPoint{ 0, 0 });
    RendererPoint one = camera_world_to_game(camera, directx11->target_width,
                                             directx11->target_height, RendererPoint{ 1, 1 });

    Directx11View view = directx11_screen_view(directx11->target_width, directx11->target_height);
    view.scale_x = one.x - origin.x;
    view.scale_y = one.y - origin.y;
    view.offset_x = origin.x;
    view.offset_y = origin.y;
    directx11_set_view(directx11, view);
}

void renderer_set_screen_space(RendererState* renderer)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    directx11_set_view(directx11,
                       directx11_screen_view(directx11->target_width, directx11->target_height));
}

void renderer_get_game_size(const RendererState& renderer, int32_t* width, int32_t* height)
{
    const Directx11State* directx11 = (const Directx11State*)renderer.backend;
    *width = directx11->game_width;
    *height = directx11->game_height;
}

RendererPoint renderer_window_to_game(const RendererState& renderer, RendererPoint window_point)
{
    const Directx11State* directx11 = (const Directx11State*)renderer.backend;

    float x = 0.0f;
    float y = 0.0f;
    float scale = 1.0f;
    directx11_get_game_placement(directx11, &x, &y, &scale);

    RendererPoint game_point = {};
    game_point.x = (window_point.x - x) / scale;
    game_point.y = (window_point.y - y) / scale;
    return game_point;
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
    handle.value = (texture->generation << HANDLE_GENERATION_SHIFT) | (slot + 1);
    return handle;
}

RendererShaderHandle renderer_create_shader(RendererState* renderer,
                                            const char* name,
                                            const char* source,
                                            uint64_t source_length)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    // Reuse a freed slot before growing the table; slot 0 is the default shader.
    uint32_t slot = DEFAULT_SHADER_SLOT + 1;
    while (slot < directx11->shader_count && directx11->shaders[slot].shader)
    {
        slot += 1;
    }

    if (slot >= DIRECTX11_MAX_SHADERS)
    {
        log_error("Shader '%s': the shader table is full (%u shaders)", name,
                  DIRECTX11_MAX_SHADERS);
        return {};
    }

    Directx11Shader* entry = directx11->shaders + slot;
    if (!directx11_create_pixel_shader(directx11, name, source, source_length, &entry->shader))
    {
        return {};
    }

    if (slot == directx11->shader_count)
    {
        directx11->shader_count += 1;
    }

    RendererShaderHandle handle = {};
    handle.value = (entry->generation << HANDLE_GENERATION_SHIFT) | slot;
    return handle;
}

void renderer_destroy_shader(RendererState* renderer, RendererShaderHandle shader)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    Directx11Shader* entry = directx11_find_shader(directx11, shader);
    if (!entry || entry == directx11->shaders + DEFAULT_SHADER_SLOT)
    {
        return;
    }

    // Quads already recorded with it are drawn first; later ones use the default.
    if (directx11->batch_shader.value == shader.value)
    {
        directx11_flush(directx11);
        directx11->batch_shader = {};
    }

    directx11_release((IUnknown**)&entry->shader);
    entry->generation = (entry->generation + 1) & HANDLE_GENERATION_MASK;
}

void renderer_set_shader(RendererState* renderer, RendererShaderHandle shader)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (!directx11_find_shader(directx11, shader))
    {
        shader = {};
    }

    if (shader.value == directx11->batch_shader.value)
    {
        return;
    }

    directx11_flush(directx11);
    directx11->batch_shader = shader;
}

void renderer_set_shader_parameters(RendererState* renderer,
                                    const RendererShaderParameters& parameters)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    if (memcmp(&parameters, &directx11->batch_parameters, sizeof(parameters)) == 0)
    {
        return;
    }

    directx11_flush(directx11);
    directx11->batch_parameters = parameters;
}

void renderer_draw_sprite(RendererState* renderer, const RendererSprite& sprite)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    const Directx11Texture* entry = directx11_find_texture(directx11, sprite.texture);
    if (!entry)
    {
        return;
    }

    RendererRect source = sprite.source;
    if (source.width == 0.0f || source.height == 0.0f)
    {
        source = RendererRect{ 0.0f, 0.0f, (float)entry->width, (float)entry->height };
    }

    // Flipping swaps the texture coordinates; the corners stay where they are.
    float inverse_width = 1.0f / (float)entry->width;
    float inverse_height = 1.0f / (float)entry->height;
    float u_left = source.x * inverse_width;
    float u_right = (source.x + source.width) * inverse_width;
    float v_top = source.y * inverse_height;
    float v_bottom = (source.y + source.height) * inverse_height;

    if (sprite.flip_x)
    {
        float swap = u_left;
        u_left = u_right;
        u_right = swap;
    }

    if (sprite.flip_y)
    {
        float swap = v_top;
        v_top = v_bottom;
        v_bottom = swap;
    }

    // Corners relative to the pivot, rotated, then moved to where the pivot is.
    RendererRect rect = sprite.rect;
    float pivot_x = rect.x + rect.width * sprite.pivot.x;
    float pivot_y = rect.y + rect.height * sprite.pivot.y;
    float left = rect.x - pivot_x;
    float right = rect.x + rect.width - pivot_x;
    float top = rect.y - pivot_y;
    float bottom = rect.y + rect.height - pivot_y;

    RendererPoint corners[VERTICES_PER_QUAD] = {
        { left, top },
        { right, top },
        { right, bottom },
        { left, bottom },
    };

    // With y pointing down, this turns clockwise on screen for a positive angle.
    float cosine = 1.0f;
    float sine = 0.0f;
    if (sprite.rotation != 0.0f)
    {
        cosine = cosf(sprite.rotation);
        sine = sinf(sprite.rotation);
    }

    for (RendererPoint& corner : corners)
    {
        float x = corner.x * cosine - corner.y * sine;
        float y = corner.x * sine + corner.y * cosine;
        corner.x = pivot_x + x;
        corner.y = pivot_y + y;
    }

    uint32_t slot = 0;
    Directx11Vertex* vertices = directx11_reserve_quad(directx11, sprite.texture.value, &slot);
    if (!vertices)
    {
        return;
    }

    uint32_t packed = directx11_pack_color(sprite.color);
    vertices[0] = { corners[0].x, corners[0].y, u_left, v_top, packed, slot };
    vertices[1] = { corners[1].x, corners[1].y, u_right, v_top, packed, slot };
    vertices[2] = { corners[2].x, corners[2].y, u_right, v_bottom, packed, slot };
    vertices[3] = { corners[3].x, corners[3].y, u_left, v_bottom, packed, slot };
}

void renderer_destroy_texture(RendererState* renderer, RendererTextureHandle texture)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    Directx11Texture* entry = directx11_find_texture(directx11, texture);
    if (!entry)
    {
        return;
    }

    // Drawing into it stops; later draws go to the game image.
    if (texture.value == directx11->current_target.value)
    {
        renderer_set_render_target(renderer, RendererTextureHandle{});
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

    directx11_release((IUnknown**)&entry->target_view);
    directx11_release((IUnknown**)&entry->view);
    directx11_release((IUnknown**)&entry->texture);
    entry->generation = (entry->generation + 1) & HANDLE_GENERATION_MASK;
}

void renderer_draw_texture(RendererState* renderer,
                           RendererTextureHandle texture,
                           RendererRect rect)
{
    // The most common draw, so it is written out: the whole texture, untinted, one lookup.
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    if (!directx11_find_texture(directx11, texture))
    {
        return;
    }

    uint32_t slot = 0;
    Directx11Vertex* corners = directx11_reserve_quad(directx11, texture.value, &slot);
    if (!corners)
    {
        return;
    }

    float right = rect.x + rect.width;
    float bottom = rect.y + rect.height;

    corners[0] = { rect.x, rect.y, 0.0f, 0.0f, WHITE_PIXEL, slot };
    corners[1] = { right, rect.y, 1.0f, 0.0f, WHITE_PIXEL, slot };
    corners[2] = { right, bottom, 1.0f, 1.0f, WHITE_PIXEL, slot };
    corners[3] = { rect.x, bottom, 0.0f, 1.0f, WHITE_PIXEL, slot };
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

bool renderer_capture_frame(RendererState* renderer,
                            uint8_t* rgba_pixels,
                            uint64_t capacity,
                            int32_t* width,
                            int32_t* height)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;
    directx11_flush(directx11);

    *width = directx11->game_width;
    *height = directx11->game_height;
    uint64_t row_bytes = (uint64_t)directx11->game_width * RGBA_BYTES_PER_PIXEL;
    if (capacity < row_bytes * (uint64_t)directx11->game_height)
    {
        log_error("Frame capture needs %llu bytes, got %llu",
                  row_bytes * (uint64_t)directx11->game_height, capacity);
        return false;
    }

    // The frame is in the game texture with a fixed game resolution, otherwise the back buffer.
    ID3D11Texture2D* back_buffer = nullptr;
    HRESULT result = S_OK;
    if (directx11->has_game_target)
    {
        back_buffer = directx11_find_texture(directx11, directx11->game_texture)->texture;
        back_buffer->AddRef();
    }
    else
    {
        result = directx11->swap_chain->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                                  (void**)&back_buffer);
    }

    if (!directx11_check_result(directx11, result, "Getting the frame to capture"))
    {
        return false;
    }

    // The back buffer can't be read by the CPU, so it is copied to a readable texture first.
    D3D11_TEXTURE2D_DESC staging_description = {};
    back_buffer->GetDesc(&staging_description);
    staging_description.Usage = D3D11_USAGE_STAGING;
    staging_description.BindFlags = 0;
    staging_description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    staging_description.MiscFlags = 0;

    ID3D11Texture2D* staging = nullptr;
    result = directx11->device->CreateTexture2D(&staging_description, nullptr, &staging);
    if (!directx11_check_result(directx11, result, "Creating the capture texture"))
    {
        back_buffer->Release();
        return false;
    }

    directx11->context->CopyResource(staging, back_buffer);
    back_buffer->Release();

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    result = directx11->context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (!directx11_check_result(directx11, result, "Reading the captured frame"))
    {
        staging->Release();
        return false;
    }

    for (int32_t row = 0; row < directx11->game_height; ++row)
    {
        const uint8_t* source = (const uint8_t*)mapped.pData + (uint64_t)row * mapped.RowPitch;
        memcpy(rgba_pixels + (uint64_t)row * row_bytes, source, (size_t)row_bytes);
    }

    directx11->context->Unmap(staging, 0);
    staging->Release();
    return true;
}

void renderer_end_frame(RendererState* renderer)
{
    Directx11State* directx11 = (Directx11State*)renderer->backend;

    directx11_flush(directx11);

    // The scaling copy isn't part of the game's frame, so it doesn't count in the stats.
    RendererFrameStats game_stats = directx11->frame_stats;
    if (directx11->has_game_target)
    {
        directx11_draw_game_to_window(directx11);
    }
    directx11->frame_stats = game_stats;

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

    // Only a present that queued a frame signals the waitable object later.
    HRESULT result = directx11->swap_chain->Present(sync_interval, flags);
    if (SUCCEEDED(result))
    {
        directx11->presented_since_wait = true;
    }
    directx11_check_result(directx11, result, "IDXGISwapChain::Present");
}

RendererFrameStats renderer_get_frame_stats(const RendererState& renderer)
{
    const Directx11State* directx11 = (const Directx11State*)renderer.backend;
    return directx11->last_frame_stats;
}

bool renderer_is_device_lost(const RendererState& renderer)
{
    const Directx11State* directx11 = (const Directx11State*)renderer.backend;
    return directx11->device_lost;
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
        HRESULT queue_result = directx11->device->QueryInterface(__uuidof(ID3D11InfoQueue),
                                                                 (void**)&directx11->info_queue);
        if (FAILED(queue_result))
        {
            log_warning("D3D11 debug messages won't be logged: no info queue");
        }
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
        if (!directx11->frame_latency_waitable)
        {
            result = E_FAIL;
        }
    }

    if (SUCCEEDED(result))
    {
        // The engine handles fullscreen itself; Alt+Enter must not switch modes behind its back.
        if (FAILED(factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER)))
        {
            log_warning("Alt+Enter could not be disabled for the window");
        }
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

static bool directx11_compile_shader(const char* source,
                                     uint64_t source_length,
                                     const char* name,
                                     const char* entry,
                                     const char* target,
                                     ID3DBlob** blob)
{
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#ifndef NDEBUG
    flags |= D3DCOMPILE_DEBUG;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    ID3DBlob* errors = nullptr;
    HRESULT result = D3DCompile(source, (SIZE_T)source_length, name, nullptr, nullptr,
                                entry, target, flags, 0, blob, &errors);

    if (errors)
    {
        log_error("%s", (const char*)errors->GetBufferPointer());
        errors->Release();
    }

    if (FAILED(result))
    {
        log_error("Shader '%s' (%s) failed to compile", name, target);
        return false;
    }

    return true;
}

// Compiles the shader header followed by source as a pixel shader. A #line directive makes
// compiler errors point at the line in source, under name.
static bool directx11_create_pixel_shader(Directx11State* directx11,
                                          const char* name,
                                          const char* source,
                                          uint64_t source_length,
                                          ID3D11PixelShader** shader)
{
    uint64_t header_length = strlen(SHADER_HEADER);
    char line_directive[SHADER_LINE_DIRECTIVE_MAX];
    int directive_length = snprintf(line_directive, sizeof(line_directive),
                                    "#line 1 \"%s\"\n", name);

    if (directive_length <= 0 || directive_length >= (int)sizeof(line_directive))
    {
        log_error("Shader name '%s' is too long", name);
        return false;
    }

    uint64_t footer_length = strlen(SHADER_FOOTER);
    uint64_t wrapping = header_length + (uint64_t)directive_length + footer_length;
    uint64_t total = wrapping + source_length;
    if (total > SHADER_SOURCE_MAX)
    {
        log_error("Shader '%s' is too long (%llu bytes, the most is %llu)", name,
                  source_length, SHADER_SOURCE_MAX - wrapping);
        return false;
    }

    char* cursor = shader_build_buffer;
    memcpy(cursor, SHADER_HEADER, (size_t)header_length);
    cursor += header_length;
    memcpy(cursor, line_directive, (size_t)directive_length);
    cursor += directive_length;
    memcpy(cursor, source, (size_t)source_length);
    cursor += source_length;
    memcpy(cursor, SHADER_FOOTER, (size_t)footer_length);

    ID3DBlob* blob = nullptr;
    if (!directx11_compile_shader(shader_build_buffer, total, name, PIXEL_ENTRY_POINT, "ps_5_0",
                                  &blob))
    {
        return false;
    }

    HRESULT result = directx11->device->CreatePixelShader(blob->GetBufferPointer(),
                                                          blob->GetBufferSize(),
                                                          nullptr,
                                                          shader);
    blob->Release();

    return directx11_check_result(directx11, result, "CreatePixelShader");
}

static bool directx11_create_shaders(Directx11State* directx11)
{
    ID3DBlob* vertex_blob = nullptr;
    if (!directx11_compile_shader(SHADER_HEADER, strlen(SHADER_HEADER), "renderer",
                                  "vs_main", "vs_5_0", &vertex_blob))
    {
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
        result = directx11->device->CreateInputLayout(INPUT_ELEMENTS,
                                                      ARRAYSIZE(INPUT_ELEMENTS),
                                                      vertex_code,
                                                      vertex_code_size,
                                                      &directx11->input_layout);
    }

    vertex_blob->Release();

    if (!directx11_check_result(directx11, result, "Creating the vertex shader and layout"))
    {
        return false;
    }

    Directx11Shader* default_shader = directx11->shaders + DEFAULT_SHADER_SLOT;
    if (!directx11_create_pixel_shader(directx11, "default", DEFAULT_PIXEL_SOURCE,
                                       strlen(DEFAULT_PIXEL_SOURCE), &default_shader->shader))
    {
        return false;
    }

    directx11->shader_count = DEFAULT_SHADER_SLOT + 1;
    return true;
}

// Returns the live shader a handle refers to (slot 0 for handle 0), or nullptr for a destroyed
// shader or garbage.
static Directx11Shader* directx11_find_shader(Directx11State* directx11,
                                              RendererShaderHandle shader)
{
    uint32_t slot = shader.value & HANDLE_SLOT_MASK;
    uint32_t generation = shader.value >> HANDLE_GENERATION_SHIFT;

    if (slot >= directx11->shader_count)
    {
        return nullptr;
    }

    Directx11Shader* entry = directx11->shaders + slot;
    if (!entry->shader || entry->generation != generation)
    {
        return nullptr;
    }

    return entry;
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

    for (uint32_t mode = 0; mode < BLEND_MODE_COUNT; ++mode)
    {
        const Directx11BlendFactors& factors = BLEND_FACTORS[mode];

        D3D11_BLEND_DESC blend_description = {};
        D3D11_RENDER_TARGET_BLEND_DESC& target = blend_description.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = factors.source;
        target.DestBlend = factors.destination;
        target.BlendOp = D3D11_BLEND_OP_ADD;
        target.SrcBlendAlpha = factors.source_alpha;
        target.DestBlendAlpha = factors.destination_alpha;
        target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

        result = directx11->device->CreateBlendState(&blend_description,
                                                     &directx11->blend_states[mode]);
        if (!directx11_check_result(directx11, result, "CreateBlendState"))
        {
            return false;
        }
    }

    // 2D shapes come in either winding, so nothing is culled.
    D3D11_RASTERIZER_DESC rasterizer_description = {};
    rasterizer_description.FillMode = D3D11_FILL_SOLID;
    rasterizer_description.CullMode = D3D11_CULL_NONE;
    rasterizer_description.DepthClipEnable = TRUE;

    result = directx11->device->CreateRasterizerState(&rasterizer_description,
                                                      &directx11->rasterizer_state);
    if (!directx11_check_result(directx11, result, "CreateRasterizerState"))
    {
        return false;
    }

    // The same, but cutting off everything outside the scissor rectangle.
    rasterizer_description.ScissorEnable = TRUE;
    result = directx11->device->CreateRasterizerState(&rasterizer_description,
                                                      &directx11->scissor_rasterizer_state);
    return directx11_check_result(directx11, result, "Creating the scissor rasterizer state");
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

    D3D11_BUFFER_DESC view_description = {};
    view_description.ByteWidth = sizeof(Directx11View);
    view_description.Usage = D3D11_USAGE_DYNAMIC;
    view_description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    view_description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    result = directx11->device->CreateBuffer(&view_description,
                                             nullptr,
                                             &directx11->view_buffer);
    if (!directx11_check_result(directx11, result, "Creating the view buffer"))
    {
        return false;
    }

    D3D11_BUFFER_DESC parameter_description = {};
    parameter_description.ByteWidth = sizeof(RendererShaderParameters);
    parameter_description.Usage = D3D11_USAGE_DYNAMIC;
    parameter_description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    parameter_description.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    result = directx11->device->CreateBuffer(&parameter_description,
                                             nullptr,
                                             &directx11->parameter_buffer);
    return directx11_check_result(directx11, result, "Creating the shader parameter buffer");
}

// Creates a texture that can be drawn into and drawn from, cleared to transparent, in a free
// slot of the texture table. Used for render targets and the fixed-resolution game image.
static bool directx11_create_target_texture(Directx11State* directx11,
                                           int32_t width,
                                           int32_t height,
                                           RendererTextureHandle* handle)
{
    uint32_t slot = 0;
    while (slot < directx11->texture_count && directx11->textures[slot].view)
    {
        slot += 1;
    }

    if (slot >= DIRECTX11_MAX_TEXTURES)
    {
        log_error("DirectX texture table is full (%u textures)", DIRECTX11_MAX_TEXTURES);
        return false;
    }

    D3D11_TEXTURE2D_DESC description = {};
    description.Width = (UINT)width;
    description.Height = (UINT)height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = BACK_BUFFER_FORMAT;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    Directx11Texture* texture = directx11->textures + slot;
    HRESULT result = directx11->device->CreateTexture2D(&description, nullptr, &texture->texture);
    if (SUCCEEDED(result))
    {
        result = directx11->device->CreateShaderResourceView(texture->texture, nullptr,
                                                             &texture->view);
    }

    if (SUCCEEDED(result))
    {
        result = directx11->device->CreateRenderTargetView(texture->texture, nullptr,
                                                           &texture->target_view);
    }

    if (!directx11_check_result(directx11, result, "Creating a render target"))
    {
        directx11_release((IUnknown**)&texture->target_view);
        directx11_release((IUnknown**)&texture->view);
        directx11_release((IUnknown**)&texture->texture);
        return false;
    }

    directx11->context->ClearRenderTargetView(texture->target_view, TRANSPARENT_COLOR);

    texture->width = width;
    texture->height = height;
    if (slot == directx11->texture_count)
    {
        directx11->texture_count += 1;
    }

    handle->value = (texture->generation << HANDLE_GENERATION_SHIFT) | (slot + 1);
    return true;
}

// The view draws go into: the current render target, else the game image (the game texture with
// a fixed resolution, otherwise the back buffer).
static ID3D11RenderTargetView* directx11_current_target_view(Directx11State* directx11)
{
    RendererTextureHandle target = directx11->current_target;
    if (target.value == 0 && directx11->has_game_target)
    {
        target = directx11->game_texture;
    }

    const Directx11Texture* entry = directx11_find_texture(directx11, target);
    if (entry && entry->target_view)
    {
        return entry->target_view;
    }

    return directx11->render_target;
}

// The view for drawing in target pixels with no camera.
static Directx11View directx11_screen_view(int32_t target_width, int32_t target_height)
{
    Directx11View view = {};
    view.scale_x = 1.0f;
    view.scale_y = 1.0f;
    view.pixels_to_device_x = DEVICE_SPAN / (float)target_width;
    view.pixels_to_device_y = DEVICE_SPAN / (float)target_height;
    view.target_width = (float)target_width;
    view.target_height = (float)target_height;
    return view;
}

// Switches the view for quads recorded from now on, flushing if it changes.
static void directx11_set_view(Directx11State* directx11, const Directx11View& view)
{
    // The blend flag belongs to the blend mode, not the view; keep it.
    Directx11View next = view;
    next.multiply_blend = directx11->batch_view.multiply_blend;

    if (memcmp(&next, &directx11->batch_view, sizeof(next)) == 0)
    {
        return;
    }

    directx11_flush(directx11);
    directx11->batch_view = next;
}

// Copies data into a dynamic constant buffer unless it already holds it. uploaded keeps what the
// buffer holds. Returns false (and logs) if the buffer couldn't be written.
static bool directx11_upload_constants(Directx11State* directx11,
                                       ID3D11Buffer* buffer,
                                       const void* data,
                                       void* uploaded,
                                       bool* is_uploaded,
                                       uint32_t size,
                                       const char* action)
{
    if (*is_uploaded && memcmp(data, uploaded, size) == 0)
    {
        return true;
    }

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT result = directx11->context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (!directx11_check_result(directx11, result, action))
    {
        return false;
    }

    memcpy(mapped.pData, data, size);
    directx11->context->Unmap(buffer, 0);
    memcpy(uploaded, data, size);
    *is_uploaded = true;
    return true;
}

// Where the game image goes in the window: scaled by the largest whole number that fits, centered.
// A window smaller than the game shrinks it to fit instead.
static void directx11_get_game_placement(const Directx11State* directx11,
                                         float* x,
                                         float* y,
                                         float* scale)
{
    if (!directx11->has_game_target)
    {
        *x = 0.0f;
        *y = 0.0f;
        *scale = 1.0f;
        return;
    }

    float fit_x = (float)directx11->width / (float)directx11->game_width;
    float fit_y = (float)directx11->height / (float)directx11->game_height;
    float fit = fit_x < fit_y ? fit_x : fit_y;
    float whole = floorf(fit);
    *scale = whole >= 1.0f ? whole : fit;

    *x = floorf(((float)directx11->width - (float)directx11->game_width * *scale) * HALF);
    *y = floorf(((float)directx11->height - (float)directx11->game_height * *scale) * HALF);
}

// Draws the game texture into the back buffer at its placement, with black around it.
static void directx11_draw_game_to_window(Directx11State* directx11)
{
    directx11_bind_pipeline(directx11, directx11->render_target, directx11->width,
                            directx11->height);
    directx11->context->ClearRenderTargetView(directx11->render_target, LETTERBOX_COLOR);

    float x = 0.0f;
    float y = 0.0f;
    float scale = 1.0f;
    directx11_get_game_placement(directx11, &x, &y, &scale);

    directx11->batch_shader = {};
    directx11->batch_parameters = {};
    directx11->batch_view = directx11_screen_view(directx11->width, directx11->height);
    directx11->batch_blend_mode = RendererBlendMode::ALPHA;
    directx11->batch_scissor_enabled = false;

    RendererState renderer = { directx11 };
    RendererRect target = { x, y, (float)directx11->game_width * scale,
                            (float)directx11->game_height * scale };
    renderer_draw_texture(&renderer, directx11->game_texture, target);
    directx11_flush(directx11);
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
        if (FAILED(queue->GetMessage(index, nullptr, &size)))
        {
            continue;
        }

        if (size > DEBUG_MESSAGE_MAX_SIZE)
        {
            log_warning("D3D11: a %llu-byte debug message was too long to show", (uint64_t)size);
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

    for (uint32_t offset = 0; offset < GPU_TIMER_FRAMES; ++offset)
    {
        // gpu_timer_frame is the oldest timer (the next to be reused), so this goes oldest first
        // and the newest finished frame is read last.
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
static void directx11_bind_pipeline(Directx11State* directx11,
                                    ID3D11RenderTargetView* target,
                                    int32_t target_width,
                                    int32_t target_height)
{
    ID3D11DeviceContext* context = directx11->context;
    UINT stride = sizeof(Directx11Vertex);
    UINT offset = 0;

    D3D11_VIEWPORT viewport = {};
    viewport.Width = (float)target_width;
    viewport.Height = (float)target_height;
    viewport.MaxDepth = 1.0f;

    context->IASetInputLayout(directx11->input_layout);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetVertexBuffers(0, 1, &directx11->vertex_buffer, &stride, &offset);
    context->IASetIndexBuffer(directx11->index_buffer, DXGI_FORMAT_R16_UINT, 0);
    context->VSSetShader(directx11->vertex_shader, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &directx11->view_buffer);
    context->PSSetConstantBuffers(0, 1, &directx11->view_buffer);
    context->PSSetConstantBuffers(1, 1, &directx11->parameter_buffer);
    context->PSSetSamplers(0, 1, &directx11->sampler);
    context->RSSetState(directx11->rasterizer_state);
    context->RSSetViewports(1, &viewport);
    // The game texture is drawn from and drawn into in turn; unbind it as an input first.
    ID3D11ShaderResourceView* no_views[BATCH_TEXTURE_SLOTS] = {};
    context->PSSetShaderResources(0, BATCH_TEXTURE_SLOTS, no_views);
    context->OMSetRenderTargets(1, &target, nullptr);
}

// Returns the live texture a handle refers to, or nullptr for 0, a destroyed texture or garbage.
static Directx11Texture* directx11_find_texture(Directx11State* directx11,
                                                RendererTextureHandle texture)
{
    uint32_t slot_plus_one = texture.value & HANDLE_SLOT_MASK;
    uint32_t generation = texture.value >> HANDLE_GENERATION_SHIFT;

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
    if (directx11->device_lost || directx11->batch_map_failed)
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
        directx11->batch_map_failed = true;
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
    // The GPU can't read a texture while drawing into it.
    if (texture_value == directx11->current_target.value && texture_value != 0)
    {
        if (!directx11->warned_self_draw)
        {
            log_warning("Skipping draws of a render target into itself");
            directx11->warned_self_draw = true;
        }
        return nullptr;
    }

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

    // A shader destroyed since it was set falls back to the default.
    Directx11Shader* shader = directx11_find_shader(directx11, directx11->batch_shader);
    if (!shader)
    {
        shader = directx11->shaders + DEFAULT_SHADER_SLOT;
    }

    // Drawing with another batch's view or parameters would be wrong; drop the batch instead.
    bool uploaded = directx11_upload_constants(directx11, directx11->view_buffer,
                                               &directx11->batch_view, &directx11->uploaded_view,
                                               &directx11->view_uploaded, sizeof(Directx11View),
                                               "Mapping the view constants") &&
                    directx11_upload_constants(directx11, directx11->parameter_buffer,
                                               &directx11->batch_parameters,
                                               &directx11->uploaded_parameters,
                                               &directx11->parameters_uploaded,
                                               sizeof(RendererShaderParameters),
                                               "Mapping the shader parameters");
    if (!uploaded)
    {
        return;
    }

    uint32_t first_vertex = directx11->vertex_ring_quad_offset * VERTICES_PER_QUAD;
    directx11->context->PSSetShader(shader->shader, nullptr, 0);
    uint32_t blend_mode = (uint32_t)directx11->batch_blend_mode;
    directx11->context->OMSetBlendState(directx11->blend_states[blend_mode], nullptr, ALL_SAMPLES);

    if (directx11->batch_scissor_enabled)
    {
        directx11->context->RSSetState(directx11->scissor_rasterizer_state);
        directx11->context->RSSetScissorRects(1, &directx11->batch_scissor);
    }
    else
    {
        directx11->context->RSSetState(directx11->rasterizer_state);
    }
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
           (directx11_pack_channel(color.green) << GREEN_SHIFT) |
           (directx11_pack_channel(color.blue) << BLUE_SHIFT) |
           (directx11_pack_channel(color.alpha) << ALPHA_SHIFT);
}

// Rounds a pixel edge to a whole pixel inside 0..size.
static LONG directx11_clamp_pixel(float value, int32_t size)
{
    float rounded = floorf(value + HALF);
    if (rounded < 0.0f)
    {
        return 0;
    }

    if (rounded > (float)size)
    {
        return (LONG)size;
    }

    return (LONG)rounded;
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
        directx11_release((IUnknown**)&directx11->textures[index - 1].target_view);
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

    directx11_release((IUnknown**)&directx11->parameter_buffer);
    directx11_release((IUnknown**)&directx11->view_buffer);
    directx11_release((IUnknown**)&directx11->index_buffer);
    directx11_release((IUnknown**)&directx11->vertex_buffer);
    directx11_release((IUnknown**)&directx11->scissor_rasterizer_state);
    directx11_release((IUnknown**)&directx11->rasterizer_state);
    for (ID3D11BlendState*& blend_state : directx11->blend_states)
    {
        directx11_release((IUnknown**)&blend_state);
    }
    directx11_release((IUnknown**)&directx11->sampler);
    directx11_release((IUnknown**)&directx11->input_layout);
    for (uint32_t index = directx11->shader_count; index > 0; --index)
    {
        directx11_release((IUnknown**)&directx11->shaders[index - 1].shader);
    }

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
