#ifndef PIZZABOX_FONT_H
#define PIZZABOX_FONT_H

#include "../core/common.h"
#include "../renderer/renderer.h"

struct Font_Color
{
    f32 red;
    f32 green;
    f32 blue;
};

void Font_DrawText(Renderer_Api* renderer_api, Renderer_State* renderer, const char* text, f32 x, f32 y, f32 scale, Font_Color color);

#endif
