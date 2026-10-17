#include "font.h"

static const u8* Font_GetGlyph(char c)
{
    static const u8 space[7] = { 0, 0, 0, 0, 0, 0, 0 };
    static const u8 a[7] = { 14, 17, 17, 31, 17, 17, 17 };
    static const u8 d[7] = { 30, 17, 17, 17, 17, 17, 30 };
    static const u8 e[7] = { 31, 16, 16, 30, 16, 16, 31 };
    static const u8 h[7] = { 17, 17, 17, 31, 17, 17, 17 };
    static const u8 i[7] = { 31, 4, 4, 4, 4, 4, 31 };
    static const u8 l[7] = { 16, 16, 16, 16, 16, 16, 31 };
    static const u8 m[7] = { 17, 27, 21, 21, 17, 17, 17 };
    static const u8 o[7] = { 14, 17, 17, 17, 17, 17, 14 };
    static const u8 p[7] = { 30, 17, 17, 30, 16, 16, 16 };
    static const u8 r[7] = { 30, 17, 17, 30, 20, 18, 17 };
    static const u8 s[7] = { 15, 16, 16, 14, 1, 1, 30 };
    static const u8 t[7] = { 31, 4, 4, 4, 4, 4, 4 };
    static const u8 w[7] = { 17, 17, 17, 21, 21, 21, 10 };
    static const u8 x[7] = { 17, 17, 10, 4, 10, 17, 17 };

    if (c >= 'a' && c <= 'z')
    {
        c = (char)(c - 'a' + 'A');
    }

    switch (c)
    {
        case 'A': return a;
        case 'D': return d;
        case 'E': return e;
        case 'H': return h;
        case 'I': return i;
        case 'L': return l;
        case 'M': return m;
        case 'O': return o;
        case 'P': return p;
        case 'R': return r;
        case 'S': return s;
        case 'T': return t;
        case 'W': return w;
        case 'X': return x;
        default: return space;
    }
}

void Font_DrawText(Renderer_Api* renderer_api, Renderer_State* renderer, const char* text, f32 x, f32 y, f32 scale, Font_Color color)
{
    f32 cursor_x = x;

    for (u32 char_index = 0; text[char_index] != 0; ++char_index)
    {
        const u8* glyph = Font_GetGlyph(text[char_index]);

        for (u32 row = 0; row < 7; ++row)
        {
            for (u32 col = 0; col < 5; ++col)
            {
                u8 mask = (u8)(1 << (4 - col));
                if ((glyph[row] & mask) != 0)
                {
                    renderer_api->draw_rect(
                        renderer,
                        cursor_x + (f32)col * scale,
                        y + (f32)row * scale,
                        scale,
                        scale,
                        color.red,
                        color.green,
                        color.blue);
                }
            }
        }

        cursor_x += 6.0f * scale;
    }
}
