#ifndef PIZZABOX_RENDERER_H
#define PIZZABOX_RENDERER_H

#include "../core/common.h"

struct Renderer_Desc
{
    void* native_window;
    i32 width;
    i32 height;
};

struct Renderer_State
{
    void* backend;
};

struct Renderer_Texture_Handle
{
    u32 value;
};

struct Renderer_Texture_Desc
{
    i32 width;
    i32 height;
    const void* rgba_pixels;
};

struct Renderer_Api
{
    bool (*init)(Renderer_State* renderer, const Renderer_Desc* desc);
    void (*begin_frame)(Renderer_State* renderer, f32 red, f32 green, f32 blue);
    void (*draw_rgb_triangle)(Renderer_State* renderer, f32 angle_radians);
    void (*draw_rect)(Renderer_State* renderer, f32 x, f32 y, f32 width, f32 height, f32 red, f32 green, f32 blue);
    Renderer_Texture_Handle (*create_texture)(Renderer_State* renderer, const Renderer_Texture_Desc* desc);
    void (*draw_texture)(Renderer_State* renderer, Renderer_Texture_Handle texture, f32 x, f32 y, f32 width, f32 height);
    void (*end_frame)(Renderer_State* renderer);
    void (*shutdown)(Renderer_State* renderer);
};

Renderer_Api Renderer_GetDirectx11Api(void);

#endif
