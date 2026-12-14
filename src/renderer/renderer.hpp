#pragma once

#include <stdint.h>

// Each graphics API implements these functions in its own file (renderer_directx11.cpp).
// The build script picks which file to compile.

struct RendererDescription
{
    void* native_window;
    int32_t width;
    int32_t height;
};

struct RendererState
{
    void* backend;
};

// A texture created by the renderer. A value of 0 means no texture.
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
};

struct RendererRect
{
    float x;
    float y;
    float width;
    float height;
};

// Creates the device and pipelines for the window. Returns false on failure.
bool renderer_init(RendererState* renderer, const RendererDescription& description);

// Clears the screen to clear_color.
void renderer_begin_frame(RendererState* renderer, RendererColor clear_color);

// Draws the demo RGB triangle, rotated by angle_radians.
void renderer_draw_rgb_triangle(RendererState* renderer, float angle_radians);

// Draws a filled rectangle in pixel coordinates.
void renderer_draw_rect(RendererState* renderer, RendererRect rect, RendererColor color);

// Uploads RGBA pixels as a texture. Returns a handle with value 0 on failure.
RendererTextureHandle renderer_create_texture(RendererState* renderer,
                                              const RendererTextureDescription& description);

// Draws a texture stretched over rect, in pixel coordinates. Ignores invalid handles.
void renderer_draw_texture(RendererState* renderer,
                           RendererTextureHandle texture,
                           RendererRect rect);

// Presents the frame.
void renderer_end_frame(RendererState* renderer);

// Releases everything the renderer created.
void renderer_shutdown(RendererState* renderer);
