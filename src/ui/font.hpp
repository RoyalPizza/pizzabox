#pragma once

#include "renderer/renderer.hpp"

// The built-in 5x7 pixel font. Covers ASCII space through underscore; lowercase letters draw as
// uppercase and other characters draw as '?'.

struct Font
{
    RendererTextureHandle texture;
};

// Builds the font's atlas texture. Returns false and logs an error on failure.
bool font_init(Font* font, RendererState* renderer);

// Frees the font's atlas texture. Drawing with the font afterwards draws nothing.
void font_shutdown(Font* font, RendererState* renderer);

// Draws text with its top-left at (x, y), each font pixel scale screen pixels wide.
// '\n' starts a new line.
void font_draw_text(RendererState* renderer,
                    const Font& font,
                    const char* text,
                    float x,
                    float y,
                    float scale,
                    RendererColor color);

// Returns the width in pixels of the longest line of text at scale.
float font_measure_text(const char* text, float scale);
