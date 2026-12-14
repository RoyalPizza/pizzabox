#include "core/file.hpp"
#include "core/log.hpp"
#include "memory/arena.hpp"
#include "platform/platform.hpp"
#include "renderer/renderer.hpp"
#include "ui/font.hpp"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <array>

// Engine checks that need no screen: each test logs its failures and the program exits non-zero
// if any failed. The window is created hidden. Usage: engine_tests

constexpr int32_t WINDOW_SIZE = 64;
constexpr uint32_t TEST_PIXEL = 0xff00ff00;
constexpr uint32_t MANY_TEXTURES = 1000;
constexpr uint64_t TEST_ARENA_SIZE = 8192;
constexpr uint64_t TEST_ALIGNMENT = 256;
constexpr float FONT_SCALE = 2.0f;

constexpr uint32_t MANY_SHADERS = 200;
constexpr uint32_t RGBA_BYTES_PER_PIXEL = 4;
constexpr uint32_t FRAME_BYTES = WINDOW_SIZE * WINDOW_SIZE * RGBA_BYTES_PER_PIXEL;
constexpr uint32_t SHADER_FILE_MAX = 16384;
constexpr uint8_t CHANNEL_MAX = 255;

// Pixel tests draw squares on a grid and read back the pixel at each square's center.
constexpr float SQUARE_SIZE = 16.0f;
constexpr int32_t SQUARE_CENTER = 8;

// Every shader the game ships must compile.
constexpr const char* SHIPPED_SHADERS[] = {
    "resources/shaders/shimmer.hlsl",
};

constexpr const char* RED_SHADER =
    "float4 ps_main(PsIn input) : SV_TARGET\n"
    "{\n"
    "    return float4(1.0f, 0.0f, 0.0f, 1.0f);\n"
    "}\n";

// Outputs parameters[0], to check parameters reach the shader.
constexpr const char* PARAMETER_SHADER =
    "float4 ps_main(PsIn input) : SV_TARGET\n"
    "{\n"
    "    return parameters[0];\n"
    "}\n";

// Uses the header's sample_slot and input.color like the default shader, but swaps red and blue.
constexpr const char* SWIZZLE_SHADER =
    "float4 ps_main(PsIn input) : SV_TARGET\n"
    "{\n"
    "    return (sample_slot(input.texture_slot, input.uv) * input.color).bgra;\n"
    "}\n";

constexpr const char* BROKEN_SHADER =
    "float4 ps_main(PsIn input) : SV_TARGET\n"
    "{\n"
    "    return not_a_variable;\n"
    "}\n";

struct TestColor
{
    uint8_t red;
    uint8_t green;
    uint8_t blue;
};

struct TestRun
{
    uint32_t checks;
    uint32_t failures;
};

static void test_check(TestRun* run, bool passed, const char* description);
static RendererTextureHandle test_create_texture(RendererState* renderer);
static void test_texture_lifetime(TestRun* run, RendererState* renderer);
static void test_font_measure(TestRun* run);
static void test_arena(TestRun* run);
static RendererShaderHandle test_create_shader(RendererState* renderer,
                                               const char* name,
                                               const char* source);
static bool test_pixel_is(const uint8_t* pixels, int32_t x, int32_t y, TestColor color);
static RendererRect test_square(int32_t column, int32_t row);
static bool test_square_is(const uint8_t* pixels, int32_t column, int32_t row, TestColor color);
static void test_shader_pixels(TestRun* run, RendererState* renderer);
static void test_shader_batching(TestRun* run, RendererState* renderer);
static void test_shader_lifetime(TestRun* run, RendererState* renderer);
static void test_shipped_shaders(TestRun* run, RendererState* renderer);

int main()
{
    TestRun run = {};

    PlatformState platform = {};
    PlatformDescription platform_description = {};
    platform_description.title = "pizzabox tests";
    platform_description.width = WINDOW_SIZE;
    platform_description.height = WINDOW_SIZE;

    if (!platform_init(&platform, platform_description))
    {
        log_error("Platform initialization failed");
        return 1;
    }

    RendererState renderer = {};
    RendererDescription renderer_description = {};
    renderer_description.native_window = platform.window_handle;
    renderer_description.width = WINDOW_SIZE;
    renderer_description.height = WINDOW_SIZE;

    if (!renderer_init(&renderer, renderer_description))
    {
        log_error("Renderer initialization failed");
        platform_shutdown(&platform);
        return 1;
    }

    test_texture_lifetime(&run, &renderer);
    test_shader_pixels(&run, &renderer);
    test_shader_batching(&run, &renderer);
    test_shader_lifetime(&run, &renderer);
    test_shipped_shaders(&run, &renderer);
    test_font_measure(&run);
    test_arena(&run);

    renderer_shutdown(&renderer);
    platform_shutdown(&platform);

    log_output("%u checks, %u failed", run.checks, run.failures);
    return run.failures == 0 ? 0 : 1;
}

static void test_check(TestRun* run, bool passed, const char* description)
{
    run->checks += 1;
    if (!passed)
    {
        run->failures += 1;
        log_error("FAILED: %s", description);
    }
}

static RendererTextureHandle test_create_texture(RendererState* renderer)
{
    RendererTextureDescription description = {};
    description.width = 1;
    description.height = 1;
    description.rgba_pixels = &TEST_PIXEL;
    return renderer_create_texture(renderer, description);
}

static void test_texture_lifetime(TestRun* run, RendererState* renderer)
{
    RendererRect rect = { 0.0f, 0.0f, 1.0f, 1.0f };

    RendererTextureHandle first = test_create_texture(renderer);
    test_check(run, first.value != 0, "a texture can be created");

    // Destroying mid-frame must flush the quads that still use it.
    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_texture(renderer, first, rect);
    renderer_destroy_texture(renderer, first);
    renderer_draw_texture(renderer, first, rect);
    renderer_end_frame(renderer);

    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "drawing a destroyed texture adds no quad");

    RendererTextureHandle second = test_create_texture(renderer);
    test_check(run, second.value != 0, "a texture can be created after a destroy");
    test_check(run, second.value != first.value, "a reused slot gets a new handle");

    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_texture(renderer, first, rect);
    renderer_draw_texture(renderer, second, rect);
    renderer_end_frame(renderer);

    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "a stale handle does not draw the slot's new texture");

    renderer_destroy_texture(renderer, first);
    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_texture(renderer, second, rect);
    renderer_end_frame(renderer);

    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "destroying a stale handle leaves the new texture alone");
    renderer_destroy_texture(renderer, second);

    // Creating and destroying far more textures than the table holds must not run out.
    bool all_created = true;
    for (uint32_t index = 0; index < MANY_TEXTURES; ++index)
    {
        RendererTextureHandle texture = test_create_texture(renderer);
        all_created = all_created && texture.value != 0;
        renderer_destroy_texture(renderer, texture);
    }
    test_check(run, all_created, "destroyed textures free their slots");

    RendererTextureHandle none = {};
    renderer_destroy_texture(renderer, none);
    test_check(run, true, "destroying handle 0 is ignored");
}

static void test_font_measure(TestRun* run)
{
    test_check(run, font_measure_text("", FONT_SCALE) == 0.0f, "empty text has no width");
    test_check(run, font_measure_text("A", FONT_SCALE) == 5.0f * FONT_SCALE,
               "one glyph is 5 pixels wide");
    test_check(run, font_measure_text("AB", FONT_SCALE) == 11.0f * FONT_SCALE,
               "two glyphs are 5 + 1 + 5 pixels wide");
    test_check(run, font_measure_text("AB\nA", FONT_SCALE) == 11.0f * FONT_SCALE,
               "the widest line sets the width");
}

static void test_arena(TestRun* run)
{
    Arena arena = {};
    test_check(run, arena_init(&arena, TEST_ARENA_SIZE, "test"), "an arena can be created");

    uint8_t* first = (uint8_t*)arena_alloc(&arena, 1, 1, "test");
    uint8_t* aligned = (uint8_t*)arena_alloc(&arena, 1, TEST_ALIGNMENT, "test");
    test_check(run, first != nullptr && aligned != nullptr, "small allocations succeed");
    test_check(run, ((uintptr_t)aligned % TEST_ALIGNMENT) == 0, "allocations are aligned");

    log_info("The next error is expected: the test overflows an arena on purpose");
    void* too_big = arena_alloc(&arena, TEST_ARENA_SIZE, 1, "test");
    test_check(run, too_big == nullptr, "an allocation larger than the arena fails");

    arena_reset(&arena);
    test_check(run, arena_get_remaining(arena) == TEST_ARENA_SIZE, "reset frees everything");
    arena_shutdown(&arena);
}

static RendererShaderHandle test_create_shader(RendererState* renderer,
                                               const char* name,
                                               const char* source)
{
    return renderer_create_shader(renderer, name, source, strlen(source));
}

static RendererRect test_square(int32_t column, int32_t row)
{
    return RendererRect{ (float)column * SQUARE_SIZE, (float)row * SQUARE_SIZE,
                         SQUARE_SIZE, SQUARE_SIZE };
}

static bool test_square_is(const uint8_t* pixels, int32_t column, int32_t row, TestColor color)
{
    int32_t size = (int32_t)SQUARE_SIZE;
    return test_pixel_is(pixels, column * size + SQUARE_CENTER, row * size + SQUARE_CENTER, color);
}

static bool test_pixel_is(const uint8_t* pixels, int32_t x, int32_t y, TestColor color)
{
    const uint8_t* pixel = pixels + (y * WINDOW_SIZE + x) * RGBA_BYTES_PER_PIXEL;
    return pixel[0] == color.red && pixel[1] == color.green && pixel[2] == color.blue;
}

// Draws with the default and custom shaders and reads the pixels back.
static void test_shader_pixels(TestRun* run, RendererState* renderer)
{
    RendererShaderHandle red = test_create_shader(renderer, "red", RED_SHADER);
    RendererShaderHandle parameter = test_create_shader(renderer, "parameter", PARAMETER_SHADER);
    RendererShaderHandle swizzle = test_create_shader(renderer, "swizzle", SWIZZLE_SHADER);
    test_check(run, red.value != 0 && parameter.value != 0 && swizzle.value != 0,
               "valid shaders compile");

    // Four 16x16 squares in the top row: default white, red shader, parameter shader set to
    // green, swizzle shader over a red rect (comes out blue).
    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });

    renderer_set_shader(renderer, red);
    renderer_draw_rect(renderer, test_square(1, 0), RendererColor{ 1, 1, 1 });

    RendererShaderParameters green = {};
    green.values[1] = 1.0f;
    green.values[3] = 1.0f;
    renderer_set_shader(renderer, parameter);
    renderer_set_shader_parameters(renderer, green);
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 1, 1, 1 });

    renderer_set_shader(renderer, swizzle);
    renderer_draw_rect(renderer, test_square(3, 0), RendererColor{ 1, 0, 0 });

    // Back to the default: a red rect stays red.
    renderer_set_shader(renderer, RendererShaderHandle{});
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 1, 0, 0 });

    std::array<uint8_t, FRAME_BYTES> pixels = {};
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);

    test_check(run, captured && width == WINDOW_SIZE && height == WINDOW_SIZE,
               "the frame can be captured");
    if (!captured)
    {
        return;
    }

    TestColor white = { CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX };
    TestColor red_color = { CHANNEL_MAX, 0, 0 };
    TestColor green_color = { 0, CHANNEL_MAX, 0 };
    TestColor blue_color = { 0, 0, CHANNEL_MAX };
    TestColor black = { 0, 0, 0 };

    test_check(run, test_square_is(pixels.data(), 0, 0, white), "the default shader draws");
    test_check(run, test_square_is(pixels.data(), 1, 0, red_color), "a custom shader draws");
    test_check(run, test_square_is(pixels.data(), 2, 0, green_color),
               "shader parameters reach the shader");
    test_check(run, test_square_is(pixels.data(), 3, 0, blue_color),
               "a custom shader can use sample_slot and the vertex color");
    test_check(run, test_square_is(pixels.data(), 0, 1, red_color),
               "setting handle 0 goes back to the default shader");
    test_check(run, test_square_is(pixels.data(), 2, 2, black), "nothing draws outside");

    renderer_destroy_shader(renderer, swizzle);
    renderer_destroy_shader(renderer, parameter);
    renderer_destroy_shader(renderer, red);
}

// Shader and parameter changes split batches; repeating the same state must not.
static void test_shader_batching(TestRun* run, RendererState* renderer)
{
    RendererShaderHandle red = test_create_shader(renderer, "red", RED_SHADER);
    RendererRect rect = { 0, 0, 1, 1 };
    RendererColor white = { 1, 1, 1 };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader(renderer, red);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader(renderer, red);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader(renderer, RendererShaderHandle{});
    renderer_draw_rect(renderer, rect, white);
    renderer_end_frame(renderer);

    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 4 && stats.draw_calls == 3,
               "a shader change starts a new draw, setting the same shader doesn't");

    RendererShaderParameters first = {};
    first.values[0] = 1.0f;
    RendererShaderParameters second = {};
    second.values[0] = 2.0f;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, red);
    renderer_set_shader_parameters(renderer, first);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader_parameters(renderer, first);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader_parameters(renderer, second);
    renderer_draw_rect(renderer, rect, white);
    renderer_end_frame(renderer);

    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 2,
               "new parameters start a new draw, the same ones don't");

    // Each frame starts on the default shader.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, rect, white);
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);
    test_check(run, captured && test_pixel_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX }),
               "a frame starts with the default shader");

    renderer_destroy_shader(renderer, red);
}

static void test_shader_lifetime(TestRun* run, RendererState* renderer)
{
    log_info("The next shader errors are expected: the test compiles broken source on purpose");
    RendererShaderHandle broken = test_create_shader(renderer, "broken", BROKEN_SHADER);
    test_check(run, broken.value == 0, "broken source returns handle 0");

    RendererShaderHandle empty = renderer_create_shader(renderer, "empty", "", 0);
    test_check(run, empty.value == 0, "empty source returns handle 0");

    // A destroyed shader's handle falls back to the default, even after its slot is reused.
    RendererShaderHandle first = test_create_shader(renderer, "red", RED_SHADER);
    renderer_destroy_shader(renderer, first);
    RendererShaderHandle second = test_create_shader(renderer, "parameter", PARAMETER_SHADER);
    test_check(run, second.value != 0 && second.value != first.value,
               "a reused shader slot gets a new handle");

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, first);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);
    test_check(run, captured && test_square_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX }),
               "a stale shader handle draws with the default shader");

    // Destroying the shader in use draws what was recorded with it first.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, second);
    renderer_draw_rect(renderer, RendererRect{ 0, 0, 1, 1 }, RendererColor{ 1, 1, 1 });
    renderer_destroy_shader(renderer, second);
    renderer_draw_rect(renderer, RendererRect{ 0, 0, 1, 1 }, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);

    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 2 && stats.draw_calls == 2,
               "destroying the shader in use flushes its quads first");

    bool all_created = true;
    for (uint32_t index = 0; index < MANY_SHADERS; ++index)
    {
        RendererShaderHandle shader = test_create_shader(renderer, "red", RED_SHADER);
        all_created = all_created && shader.value != 0;
        renderer_destroy_shader(renderer, shader);
    }
    test_check(run, all_created, "destroyed shaders free their slots");

    renderer_destroy_shader(renderer, RendererShaderHandle{});
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(), &width, &height);
    renderer_end_frame(renderer);
    test_check(run, captured && test_square_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX }),
               "the default shader can't be destroyed");
}

static void test_shipped_shaders(TestRun* run, RendererState* renderer)
{
    for (const char* path : SHIPPED_SHADERS)
    {
        std::array<char, SHADER_FILE_MAX> source = {};
        uint64_t length = 0;

        FILE* file = file_open(path, "rb");
        if (file)
        {
            length = fread(source.data(), 1, source.size(), file);
            if (fclose(file) != 0)
            {
                length = 0;
            }
        }

        RendererShaderHandle shader = renderer_create_shader(renderer, path, source.data(),
                                                             length);
        bool compiled = length > 0 && shader.value != 0;
        if (!compiled)
        {
            log_error("Shipped shader '%s' did not compile", path);
        }

        test_check(run, compiled, "a shipped shader compiles");
        renderer_destroy_shader(renderer, shader);
    }
}
