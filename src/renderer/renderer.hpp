#pragma once

#include <stdint.h>

// Each graphics API implements these functions in its own file (renderer_directx11.cpp).
// The build script picks which file to compile.
//
// Drawing is batched: draw calls only record quads, and the renderer sends them to the GPU in as
// few draws as possible. Quads are drawn in the order they were recorded. Coordinates are in
// pixels, with (0, 0) at the top-left of the window.

struct RendererDescription
{
    void* native_window;
    int32_t width;
    int32_t height;
    bool vsync;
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

struct RendererTextureDescription
{
    int32_t width;
    int32_t height;
    const void* rgba_pixels;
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

// Blocks until the swap chain can take another frame. Call it at the top of the loop, before
// reading input, so the input a frame uses is as fresh as possible. Returns at once if no frame
// was presented since the last wait.
void renderer_wait_for_frame(RendererState* renderer);

// Starts a frame and clears the screen to clear_color.
void renderer_begin_frame(RendererState* renderer, RendererColor clear_color);

// Draws a filled rectangle.
void renderer_draw_rect(RendererState* renderer, RendererRect rect, RendererColor color);

// Draws a triangle with a color per corner, blended across it. points and colors hold 3 each.
void renderer_draw_triangle(RendererState* renderer,
                            const RendererPoint* points,
                            const RendererColor* colors);

// Uploads RGBA pixels as a texture. Returns a handle with value 0 on failure.
RendererTextureHandle renderer_create_texture(RendererState* renderer,
                                              const RendererTextureDescription& description);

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

// Draws everything recorded this frame and presents it.
void renderer_end_frame(RendererState* renderer);

// Returns the counts for the last finished frame.
RendererFrameStats renderer_get_frame_stats(const RendererState& renderer);

// Returns how long the GPU took to draw the most recent frame it has finished measuring.
RendererGpuTime renderer_get_gpu_time(const RendererState& renderer);

// Releases everything the renderer created.
void renderer_shutdown(RendererState* renderer);
