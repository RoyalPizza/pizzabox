#pragma once

#include <stdint.h>

// Each graphics API implements these functions in its own file (renderer_directx11.cpp).
// The build script picks which file to compile.
//
// Drawing is batched: draw calls only record quads, and the renderer sends them to the GPU in as
// few draws as possible. Quads are drawn in the order they were recorded.
//
// Everything is in pixels, y pointing down. The game draws at its game resolution (a fixed size
// such as 320x180, or the window size); the renderer scales that up to the window (by whole
// numbers for pixel art, or any amount with RendererScaleMode::FIT) and fills the rest with black
// bars. Each frame starts in screen space,
// where (0, 0) is the top-left game pixel. renderer_set_camera switches to world pixels seen
// through a camera; renderer_set_screen_space switches back, e.g. for UI.

// How a fixed game resolution is fitted into the window.
enum class RendererScaleMode
{
    // The largest whole-number scale that fits, black bars around it: crisp pixel art.
    INTEGER,

    // Any scale that fits, keeping the aspect ratio, smoothly filtered: HD art.
    FIT,
};

// How a texture looks when it is drawn bigger, smaller or rotated.
enum class RendererTextureFilter
{
    // Nearest texel, no blending between texels: crisp pixel art. No extra memory.
    PIXEL,

    // Blends neighbouring texels and uses mipmaps when drawn small: HD art. The texture is
    // stored premultiplied (so transparent edges don't fringe) and takes a third more memory;
    // drawing it works exactly like a PIXEL texture.
    SMOOTH,
};

struct RendererDescription
{
    void* native_window;

    // The window's client size.
    int32_t width;
    int32_t height;
    bool vsync;

    // The fixed resolution the game draws at. 0 draws at the window size instead.
    int32_t game_width;
    int32_t game_height;
    RendererScaleMode scale_mode = RendererScaleMode::INTEGER;

    // Blend, filter and anti-alias in linear light instead of on sRGB numbers: half-transparent
    // things, glows and soft edges come out as bright as they should (HD art). Colors are still
    // given in sRGB; opaque, unblended pixels look the same either way. Off by default.
    bool gamma_correct = false;

    // Anti-aliasing for the game image: 1 is off (the default; upright pixel art doesn't need
    // it), 2, 4 or 8 smooth the edges of rotated sprites, triangles and meshes. Falls back to 1
    // with a warning if the GPU can't do it. Render targets made by the game are not
    // anti-aliased.
    uint32_t multisample_count = 1;
};

struct RendererState
{
    void* backend;
};

// A texture created by the renderer. A value of 0 means no texture. A handle to a destroyed
// texture stays invalid even after its slot is reused, so drawing with it does nothing.
struct RendererTextureHandle
{
    uint32_t value;
};

// A pixel shader created by the renderer. A value of 0 is the built-in default shader.
struct RendererShaderHandle
{
    uint32_t value;
};

// Values a shader reads as `float4 parameters[4]`. What they mean is up to the shader, e.g. the
// time in parameters[0].x for an animated effect.
constexpr uint32_t RENDERER_SHADER_PARAMETER_COUNT = 16;

// How many extra textures a shader can read (see renderer_set_shader_textures).
constexpr uint32_t RENDERER_SHADER_TEXTURE_COUNT = 4;

struct RendererShaderParameters
{
    float values[RENDERER_SHADER_PARAMETER_COUNT];
};

// How a texture's pixels are stored. The compressed formats take far less GPU memory; their
// data comes from a compressing tool, in 4x4-pixel blocks.
enum class RendererTextureFormat
{
    // 4 bytes a pixel: red, green, blue, alpha.
    RGBA8,

    // 8 bytes per 4x4 block (1/8 of RGBA8): opaque art, or alpha that is fully on or off.
    BC1,

    // 16 bytes per block (1/4): art with smooth alpha.
    BC3,

    // 16 bytes per block (1/4): the best quality, with or without alpha.
    BC7,
};

struct RendererTextureDescription
{
    int32_t width;
    int32_t height;

    // RGBA8: width x height pixels, rows top to bottom. Compressed: the blocks of each of the
    // mip_levels levels back to back, largest first.
    const void* pixels;
    RendererTextureFilter filter = RendererTextureFilter::PIXEL;
    RendererTextureFormat format = RendererTextureFormat::RGBA8;

    // Compressed textures only: how many mipmap levels pixels holds (the GPU can't make them for
    // compressed formats). Width and height must be multiples of 4. A SMOOTH compressed texture
    // must hold premultiplied colors; the compressing tool does that.
    uint32_t mip_levels = 1;

    // Compressed textures only: the bytes in pixels. It must be exactly what the size, format
    // and mip levels need, or the texture is refused (the GPU would read past a short buffer).
    uint64_t pixels_size = 0;

    // Whether renderer_update_texture may change its pixels later (a generated map, a paint
    // canvas). Textures that never change are faster left at false. Not for compressed textures.
    bool updatable = false;
};

struct RendererColor
{
    float red;
    float green;
    float blue;
    float alpha = 1.0f;
};

struct RendererRect
{
    float x;
    float y;
    float width;
    float height;
};

struct RendererPoint
{
    float x;
    float y;
};

// How a quad's color combines with what is already drawn.
enum class RendererBlendMode
{
    // Normal see-through drawing: color over what's behind, by alpha.
    ALPHA,

    // Adds color (times alpha) to what's behind: glows, fire, light, particles.
    ADDITIVE,

    // Multiplies what's behind by the color, scaled by alpha: shadows, tints, darkening.
    MULTIPLY,

    // Like ALPHA for colors already multiplied by their alpha, which is what a render target
    // holds after see-through things were drawn into it. Use it to draw such a render target.
    PREMULTIPLIED_ALPHA,
};

// A mesh corner: where it goes, which point of the texture it shows (0 to 1 across the whole
// texture) and a color multiplied with the texture, blended across each triangle.
struct RendererVertex
{
    float x;
    float y;
    float u;
    float v;
    RendererColor color = { 1.0f, 1.0f, 1.0f, 1.0f };
};

// Part of a texture drawn into a rectangle, optionally flipped and rotated.
struct RendererSprite
{
    RendererTextureHandle texture;

    // Where the sprite goes, before rotation.
    RendererRect rect;

    // The part of the texture, in texture pixels. A width or height of 0 means the whole texture.
    RendererRect source;

    // Multiplied with the texture: white leaves it as it is.
    RendererColor color = { 1.0f, 1.0f, 1.0f, 1.0f };

    // Mirror the texture left-right or upside down inside rect.
    bool flip_x = false;
    bool flip_y = false;

    // Radians, clockwise on screen (y points down), around pivot.
    float rotation = 0.0f;

    // The rotation center as a fraction of rect: (0, 0) is its top-left, (1, 1) its bottom-right.
    RendererPoint pivot = { 0.5f, 0.5f };
};

// x and y are the world pixel shown at the center of the view. zoom 2 shows each world pixel as
// 2x2 game pixels; whole numbers keep pixel art even.
struct RendererCamera
{
    float x;
    float y;
    float zoom = 1.0f;
};

// Counts for the last finished frame, for profiling.
struct RendererFrameStats
{
    uint32_t quads;
    uint32_t draw_calls;
};

// GPU time for a recent frame. GPU timings arrive a few frames late; available is false until
// the first one does, or if the GPU can't measure.
struct RendererGpuTime
{
    bool available;
    double milliseconds;
};

// Creates the device, swap chain and pipeline for the window. Returns false on failure.
bool renderer_init(RendererState* renderer, const RendererDescription& description);

// Resizes the swap chain to the window's new client size. Returns false on failure.
// Ignored when width or height is 0 (a minimized window).
bool renderer_resize(RendererState* renderer, int32_t width, int32_t height);

// Turns waiting for the display's refresh on or off, from the next frame.
void renderer_set_vsync(RendererState* renderer, bool vsync);

// Asks for exclusive fullscreen (the swap chain owns the display) or not. Pair it with the
// platform's EXCLUSIVE_FULLSCREEN window mode, which makes the window cover the monitor first.
// Taken at the next begin_frame while the window is shown and in front, and again after an
// alt-tab (when Windows takes it away). If it fails, the game keeps running in its window.
// Leaving happens at once and resizes the back buffers: call it between frames, as anything drawn
// earlier in the frame is lost.
void renderer_set_exclusive_fullscreen(RendererState* renderer, bool exclusive);

// Returns whether the swap chain is in exclusive fullscreen right now.
bool renderer_is_exclusive_fullscreen(const RendererState& renderer);

// Blocks until the swap chain can take another frame. Call it at the top of the loop, before
// reading input, so the input a frame uses is as fresh as possible. Returns at once if no frame
// was presented since the last wait.
void renderer_wait_for_frame(RendererState* renderer);

// Starts a frame and clears the screen to clear_color.
void renderer_begin_frame(RendererState* renderer, RendererColor clear_color);

// Draws after this blend with mode. Every frame starts with ALPHA.
void renderer_set_blend_mode(RendererState* renderer, RendererBlendMode mode);

// Creates a texture the game can draw into (see renderer_set_render_target) and draw like any
// other texture: minimaps, full-screen effects, lighting. It starts transparent and keeps what is
// drawn into it until cleared. Where see-through things were drawn into it, its colors come out
// premultiplied by alpha, so draw it with PREMULTIPLIED_ALPHA unless it is fully opaque. Destroy
// it with renderer_destroy_texture. Returns handle 0 and logs on failure.
RendererTextureHandle renderer_create_render_target(RendererState* renderer,
                                                    int32_t width,
                                                    int32_t height);

// Draws after this go into target, in its pixels with (0, 0) at its top-left; handle 0 goes back
// to the game image. Switching resets the camera and the scissor (they are in target pixels).
// A target can't be drawn into itself; such draws are skipped. Every frame starts on the game
// image.
void renderer_set_render_target(RendererState* renderer, RendererTextureHandle target);

// Fills the current target (the game image or a render target) with color, ignoring scissor.
void renderer_clear(RendererState* renderer, RendererColor color);

// Draws after this only show inside rect, in the current target's pixels (screen space,
// whatever the camera). Anything outside is cut off, even half a sprite. For scrolling lists and
// text boxes. Every frame starts with no scissor.
void renderer_set_scissor(RendererState* renderer, RendererRect rect);

// Draws after this show everywhere again.
void renderer_clear_scissor(RendererState* renderer);

// Draws after this are in world pixels seen through camera. Every frame starts in screen space.
void renderer_set_camera(RendererState* renderer, const RendererCamera& camera);

// Draws after this are in game pixels, (0, 0) at the top-left, unaffected by any camera.
void renderer_set_screen_space(RendererState* renderer);

// Returns the game resolution: the fixed size given at init, or the window size.
void renderer_get_game_size(const RendererState& renderer, int32_t* width, int32_t* height);

// Converts a window position (e.g. the mouse) to game pixels, undoing the scaling and the black
// bars. Points in the bars land outside 0..game size.
RendererPoint renderer_window_to_game(const RendererState& renderer, RendererPoint window_point);

// Draws a filled rectangle.
void renderer_draw_rect(RendererState* renderer, RendererRect rect, RendererColor color);

// Draws a triangle with a color per corner, blended across it. points and colors hold 3 each.
void renderer_draw_triangle(RendererState* renderer,
                            const RendererPoint* points,
                            const RendererColor* colors);

// Uploads RGBA pixels as a texture. Returns a handle with value 0 on failure.
RendererTextureHandle renderer_create_texture(RendererState* renderer,
                                              const RendererTextureDescription& description);

// Creates a pixel shader from bytecode that build.bat compiled (tools/compile_shaders.cpp) from
// an .hlsl file defining
//     float4 ps_main(PsIn input) : SV_TARGET
// with the engine's header in front (see renderer/shader_source.hpp). Shader errors fail the
// build, not the game. name labels log messages. Returns handle 0 and logs on failure.
RendererShaderHandle renderer_create_shader(RendererState* renderer,
                                            const char* name,
                                            const void* bytecode,
                                            uint64_t bytecode_size);

// Releases a shader. Draws set to use it go back to the default. Ignores invalid handles.
void renderer_destroy_shader(RendererState* renderer, RendererShaderHandle shader);

// Draws after this use shader; handle 0 or an invalid handle is the default. Every frame starts
// with the default.
void renderer_set_shader(RendererState* renderer, RendererShaderHandle shader);

// Sets the parameters for draws after this. Every frame starts with all zeros.
void renderer_set_shader_parameters(RendererState* renderer,
                                    const RendererShaderParameters& parameters);

// Sets the extra textures custom shaders read as sample_shader_texture(0 to 3, uv): a mask, a
// palette, noise, a light map (render targets work too, but not the one being drawn into).
// textures holds count handles, count at most RENDERER_SHADER_TEXTURE_COUNT; the rest are
// cleared. A change starts a new draw. Every frame starts with none.
void renderer_set_shader_textures(RendererState* renderer,
                                  const RendererTextureHandle* textures,
                                  uint32_t count);

// Draws a sprite: flipped, rotated and tinted as it says. Ignores invalid texture handles.
void renderer_draw_sprite(RendererState* renderer, const RendererSprite& sprite);

// Draws triangles: every 3 indices pick 3 of the vertices. For skeletal animation, squash and
// stretch, ropes, curved terrain. texture 0 draws untextured (vertex colors only); another invalid
// handle draws nothing. A triangle with an index past vertex_count is skipped. Meshes batch with
// everything else, in order.
void renderer_draw_mesh(RendererState* renderer,
                        RendererTextureHandle texture,
                        const RendererVertex* vertices,
                        uint32_t vertex_count,
                        const uint16_t* indices,
                        uint32_t index_count);

// Replaces the width x height pixels at (x, y) of an updatable texture with rgba_pixels (rows
// top to bottom, 4 bytes a pixel). Quads drawn earlier in the frame still show the old pixels.
// Returns false and logs if the texture isn't updatable or the region is outside it.
bool renderer_update_texture(RendererState* renderer,
                             RendererTextureHandle texture,
                             int32_t x,
                             int32_t y,
                             int32_t width,
                             int32_t height,
                             const void* rgba_pixels);

// Releases a texture. Ignores invalid handles.
void renderer_destroy_texture(RendererState* renderer, RendererTextureHandle texture);

// Draws a whole texture stretched over rect. Ignores invalid handles.
void renderer_draw_texture(RendererState* renderer,
                           RendererTextureHandle texture,
                           RendererRect rect);

// Draws the part of a texture inside source (in texture pixels) over rect, multiplied by
// color. Ignores invalid handles.
void renderer_draw_texture_region(RendererState* renderer,
                                  RendererTextureHandle texture,
                                  RendererRect rect,
                                  RendererRect source,
                                  RendererColor color);

// Draws everything recorded so far this frame and copies the frame, at game resolution, into
// rgba_pixels (4 bytes a pixel, rows top to bottom), for screenshots and tests. Call between
// begin_frame and end_frame. Sets width and height. Returns false if capacity is too small or the
// copy fails.
bool renderer_capture_frame(RendererState* renderer,
                            uint8_t* rgba_pixels,
                            uint64_t capacity,
                            int32_t* width,
                            int32_t* height);

// Draws everything recorded this frame and presents it.
void renderer_end_frame(RendererState* renderer);

// Returns the counts for the last finished frame.
RendererFrameStats renderer_get_frame_stats(const RendererState& renderer);

// Returns true once the GPU device is gone (driver crash or update, GPU removed). Nothing is
// drawn after that; the game should save what it can and quit.
bool renderer_is_device_lost(const RendererState& renderer);

// Returns how long the GPU took to draw the most recent frame it has finished measuring.
RendererGpuTime renderer_get_gpu_time(const RendererState& renderer);

// Releases everything the renderer created.
void renderer_shutdown(RendererState* renderer);
