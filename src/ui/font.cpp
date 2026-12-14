#include "ui/font.hpp"

#include "core/log.hpp"

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <array>

constexpr uint32_t FONT_GLYPH_WIDTH = 5;
constexpr uint32_t FONT_GLYPH_HEIGHT = 7;
constexpr float FONT_ADVANCE = 6.0f;
constexpr float FONT_LINE_HEIGHT = 8.0f;

// The atlas is a grid of cells, each a glyph plus a blank pixel on the right and bottom so
// neighbours never touch.
constexpr uint32_t FONT_CELL_WIDTH = FONT_GLYPH_WIDTH + 1;
constexpr uint32_t FONT_CELL_HEIGHT = FONT_GLYPH_HEIGHT + 1;
constexpr uint32_t FONT_ATLAS_COLUMNS = 16;
constexpr uint32_t FONT_ATLAS_ROWS = 4;
constexpr uint32_t FONT_ATLAS_WIDTH = FONT_CELL_WIDTH * FONT_ATLAS_COLUMNS;
constexpr uint32_t FONT_ATLAS_HEIGHT = FONT_CELL_HEIGHT * FONT_ATLAS_ROWS;
constexpr uint32_t RGBA_BYTES_PER_PIXEL = 4;
constexpr uint8_t CHANNEL_MAX = 255;

constexpr char FONT_FIRST_CHARACTER = ' ';
constexpr char FONT_LAST_CHARACTER = '_';
constexpr char FONT_FALLBACK_CHARACTER = '?';

struct FontGlyph
{
    char character;
    const char* rows[FONT_GLYPH_HEIGHT];
};

// One entry per character from FONT_FIRST_CHARACTER to FONT_LAST_CHARACTER, in order.
// '#' is a lit pixel.
constexpr FontGlyph FONT_GLYPHS[] = {
    { ' ', { ".....", ".....", ".....", ".....", ".....", ".....", "....." } },
    { '!', { "..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.." } },
    { '"', { ".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....." } },
    { '#', { ".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#." } },
    { '$', { "..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.." } },
    { '%', { "##...", "##..#", "...#.", "..#..", ".#...", "#..##", "...##" } },
    { '&', { ".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#" } },
    { '\'', { "..#..", "..#..", ".....", ".....", ".....", ".....", "....." } },
    { '(', { "...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#." } },
    { ')', { ".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..." } },
    { '*', { ".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....." } },
    { '+', { ".....", "..#..", "..#..", "#####", "..#..", "..#..", "....." } },
    { ',', { ".....", ".....", ".....", ".....", ".##..", "..#..", ".#..." } },
    { '-', { ".....", ".....", ".....", "#####", ".....", ".....", "....." } },
    { '.', { ".....", ".....", ".....", ".....", ".....", ".##..", ".##.." } },
    { '/', { ".....", "....#", "...#.", "..#..", ".#...", "#....", "....." } },
    { '0', { ".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###." } },
    { '1', { "..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###." } },
    { '2', { ".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####" } },
    { '3', { "#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###." } },
    { '4', { "...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#." } },
    { '5', { "#####", "#....", "####.", "....#", "....#", "#...#", ".###." } },
    { '6', { "..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###." } },
    { '7', { "#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..." } },
    { '8', { ".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###." } },
    { '9', { ".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.." } },
    { ':', { ".....", ".##..", ".##..", ".....", ".##..", ".##..", "....." } },
    { ';', { ".....", ".##..", ".##..", ".....", ".##..", "..#..", ".#..." } },
    { '<', { "...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#." } },
    { '=', { ".....", ".....", "#####", ".....", "#####", ".....", "....." } },
    { '>', { ".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..." } },
    { '?', { ".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.." } },
    { '@', { ".###.", "#...#", "....#", ".##.#", "#.#.#", "#.#.#", ".###." } },
    { 'A', { ".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" } },
    { 'B', { "####.", "#...#", "#...#", "####.", "#...#", "#...#", "####." } },
    { 'C', { ".###.", "#...#", "#....", "#....", "#....", "#...#", ".###." } },
    { 'D', { "####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####." } },
    { 'E', { "#####", "#....", "#....", "####.", "#....", "#....", "#####" } },
    { 'F', { "#####", "#....", "#....", "####.", "#....", "#....", "#...." } },
    { 'G', { ".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####" } },
    { 'H', { "#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" } },
    { 'I', { "#####", "..#..", "..#..", "..#..", "..#..", "..#..", "#####" } },
    { 'J', { "..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.." } },
    { 'K', { "#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#" } },
    { 'L', { "#....", "#....", "#....", "#....", "#....", "#....", "#####" } },
    { 'M', { "#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#" } },
    { 'N', { "#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#" } },
    { 'O', { ".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###." } },
    { 'P', { "####.", "#...#", "#...#", "####.", "#....", "#....", "#...." } },
    { 'Q', { ".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#" } },
    { 'R', { "####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#" } },
    { 'S', { ".####", "#....", "#....", ".###.", "....#", "....#", "####." } },
    { 'T', { "#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.." } },
    { 'U', { "#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###." } },
    { 'V', { "#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.." } },
    { 'W', { "#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#." } },
    { 'X', { "#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#" } },
    { 'Y', { "#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.." } },
    { 'Z', { "#####", "....#", "...#.", "..#..", ".#...", "#....", "#####" } },
    { '[', { ".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###." } },
    { '\\', { ".....", "#....", ".#...", "..#..", "...#.", "....#", "....." } },
    { ']', { ".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###." } },
    { '^', { "..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....." } },
    { '_', { ".....", ".....", ".....", ".....", ".....", ".....", "#####" } },
};

constexpr uint32_t FONT_GLYPH_COUNT = sizeof(FONT_GLYPHS) / sizeof(FONT_GLYPHS[0]);
static_assert(FONT_GLYPH_COUNT == FONT_LAST_CHARACTER - FONT_FIRST_CHARACTER + 1,
              "FONT_GLYPHS must hold every character from first to last");
static_assert(FONT_GLYPH_COUNT <= FONT_ATLAS_COLUMNS * FONT_ATLAS_ROWS,
              "the atlas is too small for every glyph");

static uint32_t font_glyph_index(char character);

bool font_init(Font* font, RendererState* renderer)
{
    *font = {};
    std::array<uint8_t, FONT_ATLAS_WIDTH * FONT_ATLAS_HEIGHT * RGBA_BYTES_PER_PIXEL> pixels = {};

    for (uint32_t index = 0; index < FONT_GLYPH_COUNT; ++index)
    {
        const FontGlyph& glyph = FONT_GLYPHS[index];
        assert(glyph.character == FONT_FIRST_CHARACTER + (char)index);

        uint32_t cell_x = (index % FONT_ATLAS_COLUMNS) * FONT_CELL_WIDTH;
        uint32_t cell_y = (index / FONT_ATLAS_COLUMNS) * FONT_CELL_HEIGHT;

        for (uint32_t row = 0; row < FONT_GLYPH_HEIGHT; ++row)
        {
            assert(strlen(glyph.rows[row]) == FONT_GLYPH_WIDTH);

            for (uint32_t column = 0; column < FONT_GLYPH_WIDTH; ++column)
            {
                if (glyph.rows[row][column] != '#')
                {
                    continue;
                }

                uint32_t pixel_index = (cell_y + row) * FONT_ATLAS_WIDTH + cell_x + column;
                uint8_t* pixel = &pixels[pixel_index * RGBA_BYTES_PER_PIXEL];
                pixel[0] = CHANNEL_MAX;
                pixel[1] = CHANNEL_MAX;
                pixel[2] = CHANNEL_MAX;
                pixel[3] = CHANNEL_MAX;
            }
        }
    }

    RendererTextureDescription description = {};
    description.width = (int32_t)FONT_ATLAS_WIDTH;
    description.height = (int32_t)FONT_ATLAS_HEIGHT;
    description.pixels = pixels.data();

    font->texture = renderer_create_texture(renderer, description);
    if (font->texture.value == 0)
    {
        log_error("Font atlas texture could not be created");
        return false;
    }

    return true;
}

void font_shutdown(Font* font, RendererState* renderer)
{
    renderer_destroy_texture(renderer, font->texture);
    *font = {};
}

void font_draw_text(RendererState* renderer,
                    const Font& font,
                    const char* text,
                    float x,
                    float y,
                    float scale,
                    RendererColor color)
{
    float cursor_x = x;
    float cursor_y = y;
    float glyph_width = (float)FONT_GLYPH_WIDTH * scale;
    float glyph_height = (float)FONT_GLYPH_HEIGHT * scale;

    for (const char* character = text; *character != 0; ++character)
    {
        if (*character == '\n')
        {
            cursor_x = x;
            cursor_y += FONT_LINE_HEIGHT * scale;
            continue;
        }

        if (*character != ' ')
        {
            uint32_t index = font_glyph_index(*character);

            RendererRect source = {};
            source.x = (float)((index % FONT_ATLAS_COLUMNS) * FONT_CELL_WIDTH);
            source.y = (float)((index / FONT_ATLAS_COLUMNS) * FONT_CELL_HEIGHT);
            source.width = (float)FONT_GLYPH_WIDTH;
            source.height = (float)FONT_GLYPH_HEIGHT;

            RendererRect target = { cursor_x, cursor_y, glyph_width, glyph_height };
            renderer_draw_texture_region(renderer, font.texture, target, source, color);
        }

        cursor_x += FONT_ADVANCE * scale;
    }
}

float font_measure_text(const char* text, float scale)
{
    uint32_t longest = 0;
    uint32_t current = 0;

    for (const char* character = text; *character != 0; ++character)
    {
        if (*character == '\n')
        {
            current = 0;
            continue;
        }

        current += 1;
        if (current > longest)
        {
            longest = current;
        }
    }

    // The last glyph has no gap after it.
    if (longest == 0)
    {
        return 0.0f;
    }

    return ((float)longest * FONT_ADVANCE - (FONT_ADVANCE - (float)FONT_GLYPH_WIDTH)) * scale;
}

static uint32_t font_glyph_index(char character)
{
    if (character >= 'a' && character <= 'z')
    {
        character = (char)(character - 'a' + 'A');
    }

    if (character < FONT_FIRST_CHARACTER || character > FONT_LAST_CHARACTER)
    {
        character = FONT_FALLBACK_CHARACTER;
    }

    return (uint32_t)(character - FONT_FIRST_CHARACTER);
}
