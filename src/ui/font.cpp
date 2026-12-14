#include "ui/font.hpp"

#include <stdint.h>

constexpr uint32_t FONT_GLYPH_WIDTH = 5;
constexpr uint32_t FONT_GLYPH_HEIGHT = 7;
constexpr float FONT_GLYPH_ADVANCE = 6.0f;

// One row per byte, top to bottom. The low FONT_GLYPH_WIDTH bits are the pixels,
// most significant bit on the left.
struct FontGlyph
{
    char character;
    uint8_t rows[FONT_GLYPH_HEIGHT];
};

constexpr FontGlyph FONT_GLYPHS[] = {
    { 'A', { 14, 17, 17, 31, 17, 17, 17 } },
    { 'D', { 30, 17, 17, 17, 17, 17, 30 } },
    { 'E', { 31, 16, 16, 30, 16, 16, 31 } },
    { 'H', { 17, 17, 17, 31, 17, 17, 17 } },
    { 'I', { 31, 4, 4, 4, 4, 4, 31 } },
    { 'L', { 16, 16, 16, 16, 16, 16, 31 } },
    { 'M', { 17, 27, 21, 21, 17, 17, 17 } },
    { 'O', { 14, 17, 17, 17, 17, 17, 14 } },
    { 'P', { 30, 17, 17, 30, 16, 16, 16 } },
    { 'R', { 30, 17, 17, 30, 20, 18, 17 } },
    { 'S', { 15, 16, 16, 14, 1, 1, 30 } },
    { 'T', { 31, 4, 4, 4, 4, 4, 4 } },
    { 'W', { 17, 17, 17, 21, 21, 21, 10 } },
    { 'X', { 17, 17, 10, 4, 10, 17, 17 } },
};

static const FontGlyph* font_find_glyph(char character);
static void font_draw_glyph(RendererState* renderer,
                            const FontGlyph& glyph,
                            float x,
                            float y,
                            float scale,
                            RendererColor color);

void font_draw_text(RendererState* renderer,
                    const char* text,
                    float x,
                    float y,
                    float scale,
                    RendererColor color)
{
    float cursor_x = x;

    for (uint32_t index = 0; text[index] != 0; ++index)
    {
        const FontGlyph* glyph = font_find_glyph(text[index]);
        if (glyph)
        {
            font_draw_glyph(renderer, *glyph, cursor_x, y, scale, color);
        }

        cursor_x += FONT_GLYPH_ADVANCE * scale;
    }
}

static const FontGlyph* font_find_glyph(char character)
{
    if (character >= 'a' && character <= 'z')
    {
        character = (char)(character - 'a' + 'A');
    }

    for (const FontGlyph& glyph : FONT_GLYPHS)
    {
        if (glyph.character == character)
        {
            return &glyph;
        }
    }

    return nullptr;
}

static void font_draw_glyph(RendererState* renderer,
                            const FontGlyph& glyph,
                            float x,
                            float y,
                            float scale,
                            RendererColor color)
{
    for (uint32_t row = 0; row < FONT_GLYPH_HEIGHT; ++row)
    {
        for (uint32_t column = 0; column < FONT_GLYPH_WIDTH; ++column)
        {
            uint8_t mask = (uint8_t)(1 << (FONT_GLYPH_WIDTH - 1 - column));
            if ((glyph.rows[row] & mask) == 0)
            {
                continue;
            }

            RendererRect pixel = {};
            pixel.x = x + (float)column * scale;
            pixel.y = y + (float)row * scale;
            pixel.width = scale;
            pixel.height = scale;
            renderer_draw_rect(renderer, pixel, color);
        }
    }
}
