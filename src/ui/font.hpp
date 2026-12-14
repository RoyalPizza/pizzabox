#pragma once

#include "renderer/renderer.hpp"

// Draws text with the built-in 5x7 pixel font, top-left at (x, y), each font pixel scale
// screen pixels wide. Letters without a glyph draw as blank space.
void font_draw_text(RendererState* renderer,
                    const char* text,
                    float x,
                    float y,
                    float scale,
                    RendererColor color);
