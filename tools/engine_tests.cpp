#include "core/file.hpp"
#include "core/log.hpp"
#include "memory/arena.hpp"
#include "platform/platform.hpp"
#include "renderer/camera.hpp"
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

// The camera tests look at a far-away spot, so world and screen positions can't be confused.
constexpr float CAMERA_SPOT = 1000.0f;
constexpr float CAMERA_ZOOM = 2.0f;

// The fixed game resolution test: a 32x24 game in the 64x64 window scales by 2 with 8-pixel
// bars above and below.
constexpr int32_t FIXED_GAME_WIDTH = 32;
constexpr int32_t FIXED_GAME_HEIGHT = 24;
constexpr float FIXED_GAME_SCALE = 2.0f;
constexpr float FIXED_GAME_BAR = 8.0f;

// Sprite tests use a 2x1 texture, red on the left and green on the right, and its 1x2 twin,
// red on top and green below.
constexpr uint32_t RED_PIXEL = 0xff0000ff;
constexpr uint32_t GREEN_PIXEL = 0xff00ff00;
constexpr uint32_t RED_GREEN_PIXELS[] = { RED_PIXEL, GREEN_PIXEL };
constexpr float QUARTER_TURN = 1.57079632679f;
constexpr float HALF_TURN = 3.14159265359f;

// Blend tests draw over a mid-grey background. A channel may be off by this much from rounding.
constexpr float BLEND_GREY = 0.5f;
constexpr int32_t BLEND_TOLERANCE = 2;
constexpr float CHANNEL_SCALE = 255.0f;
constexpr float ROUND_UP = 0.5f;
constexpr uint32_t RGB_CHANNELS = 3;

// Render target tests use a target two squares wide and tall.
constexpr int32_t TARGET_SIZE = 32;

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
static bool test_capture(RendererState* renderer, uint8_t* pixels, uint64_t capacity);
static void test_camera_drawing(TestRun* run, RendererState* renderer);
static void test_sprites(TestRun* run, RendererState* renderer);
static bool test_pixel_near(const uint8_t* pixels, int32_t x, int32_t y,
                            float red, float green, float blue);
static void test_blend_modes(TestRun* run, RendererState* renderer);
static void test_scissor(TestRun* run, RendererState* renderer);
static void test_render_targets(TestRun* run, RendererState* renderer);
static void test_camera_math(TestRun* run);
static void test_fixed_game_resolution(TestRun* run,
                                       RendererState* renderer,
                                       const PlatformState& platform);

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
    test_camera_drawing(&run, &renderer);
    test_sprites(&run, &renderer);
    test_blend_modes(&run, &renderer);
    test_scissor(&run, &renderer);
    test_render_targets(&run, &renderer);
    test_camera_math(&run);
    test_fixed_game_resolution(&run, &renderer, platform);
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

// Captures the frame so far and ends the frame. Returns false if the capture failed.
static bool test_capture(RendererState* renderer, uint8_t* pixels, uint64_t capacity)
{
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels, capacity, &width, &height);
    renderer_end_frame(renderer);
    return captured;
}

static void test_camera_drawing(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    // Zoom 1: the camera's spot is the center of the 64x64 view, game pixel 32.
    RendererCamera camera = { CAMERA_SPOT, CAMERA_SPOT, 1.0f };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, camera);
    RendererRect spot_square = { CAMERA_SPOT, CAMERA_SPOT, SQUARE_SIZE, SQUARE_SIZE };
    renderer_draw_rect(renderer, spot_square, RendererColor{ 1, 0, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 2, 2, red),
               "the camera's spot is drawn at the center of the view");
    test_check(run, captured && test_square_is(pixels.data(), 1, 1, black),
               "nothing else moves into view");

    // Zoom 2: an 8x8 world rect covers 16x16 game pixels; a rect half a square up-left of the spot
    // lands one square up-left. Screen space afterwards ignores the camera.
    RendererCamera zoomed = { CAMERA_SPOT, CAMERA_SPOT, CAMERA_ZOOM };
    float world_square = SQUARE_SIZE / CAMERA_ZOOM;
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, zoomed);
    float before_spot = CAMERA_SPOT - world_square;
    RendererRect at_spot = { CAMERA_SPOT, CAMERA_SPOT, world_square, world_square };
    RendererRect before = { before_spot, before_spot, world_square, world_square };
    renderer_draw_rect(renderer, at_spot, RendererColor{ 1, 0, 0 });
    renderer_draw_rect(renderer, before, RendererColor{ 0, 1, 0 });
    renderer_set_screen_space(renderer);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 2, 2, red), "zoom scales the world");
    test_check(run, captured && test_square_is(pixels.data(), 1, 1, green),
               "zoom keeps the camera's spot centered");
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green),
               "screen space ignores the camera");
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, black),
               "zoomed rects don't spill");

    // A new frame starts in screen space.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red),
               "a frame starts in screen space");

    // A camera change starts a new draw; setting the same camera again doesn't.
    RendererRect rect = { 0, 0, 1, 1 };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, rect, RendererColor{ 1, 1, 1 });
    renderer_set_camera(renderer, camera);
    renderer_draw_rect(renderer, rect, RendererColor{ 1, 1, 1 });
    renderer_set_camera(renderer, camera);
    renderer_draw_rect(renderer, rect, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 2,
               "a camera change starts a new draw, the same camera doesn't");
}

static void test_camera_math(TestRun* run)
{
    RendererCamera camera = { CAMERA_SPOT, CAMERA_SPOT, CAMERA_ZOOM };
    float half_view = (float)WINDOW_SIZE / CAMERA_ZOOM / 2.0f;

    RendererRect view = camera_get_view(camera, WINDOW_SIZE, WINDOW_SIZE);
    test_check(run, view.x == CAMERA_SPOT - half_view && view.y == CAMERA_SPOT - half_view &&
                        view.width == 2.0f * half_view && view.height == 2.0f * half_view,
               "the view is the world area the camera shows");

    RendererPoint corner = camera_game_to_world(camera, WINDOW_SIZE, WINDOW_SIZE,
                                                RendererPoint{ 0.0f, 0.0f });
    test_check(run, corner.x == view.x && corner.y == view.y,
               "game pixel 0,0 is the view's top-left in the world");

    RendererPoint world = { CAMERA_SPOT + 3.0f, CAMERA_SPOT - 5.0f };
    RendererPoint round_trip = camera_game_to_world(
        camera, WINDOW_SIZE, WINDOW_SIZE, camera_world_to_game(camera, WINDOW_SIZE, WINDOW_SIZE,
                                                               world));
    test_check(run, round_trip.x == world.x && round_trip.y == world.y,
               "world to game and back is the same point");

    RendererRect inside = { CAMERA_SPOT, CAMERA_SPOT, 1.0f, 1.0f };
    RendererRect edge = { view.x - 1.0f, view.y - 1.0f, 2.0f, 2.0f };
    RendererRect outside = { view.x + view.width, CAMERA_SPOT, 1.0f, 1.0f };
    test_check(run, camera_is_visible(camera, WINDOW_SIZE, WINDOW_SIZE, inside),
               "a rect in the view is visible");
    test_check(run, camera_is_visible(camera, WINDOW_SIZE, WINDOW_SIZE, edge),
               "a rect crossing the view's edge is visible");
    test_check(run, !camera_is_visible(camera, WINDOW_SIZE, WINDOW_SIZE, outside),
               "a rect just past the view is not visible");
}

// Restarts the renderer with a fixed 32x24 game resolution in the 64x64 window.
static void test_fixed_game_resolution(TestRun* run,
                                       RendererState* renderer,
                                       const PlatformState& platform)
{
    RendererPoint window_point = { 10.0f, 10.0f };
    RendererPoint same = renderer_window_to_game(*renderer, window_point);
    test_check(run, same.x == window_point.x && same.y == window_point.y,
               "without a fixed resolution, window and game pixels are the same");

    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.game_width = FIXED_GAME_WIDTH;
    description.game_height = FIXED_GAME_HEIGHT;

    bool started = renderer_init(renderer, description);
    test_check(run, started, "the renderer starts with a fixed game resolution");
    if (!started)
    {
        return;
    }

    int32_t game_width = 0;
    int32_t game_height = 0;
    renderer_get_game_size(*renderer, &game_width, &game_height);
    test_check(run, game_width == FIXED_GAME_WIDTH && game_height == FIXED_GAME_HEIGHT,
               "the game size is the fixed resolution");

    // The game draws in game pixels; the capture is at game resolution.
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);

    test_check(run, captured && width == FIXED_GAME_WIDTH && height == FIXED_GAME_HEIGHT,
               "the capture is at game resolution");
    const uint8_t* red_pixel = pixels.data() + (SQUARE_CENTER * FIXED_GAME_WIDTH + SQUARE_CENTER) *
                                                   RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && red_pixel[0] == CHANNEL_MAX && red_pixel[1] == 0,
               "drawing goes into the game image");

    // 32x24 scaled by 2 is 64x48, centered with 8 pixels above and below.
    RendererPoint bar_end = { 0.0f, FIXED_GAME_BAR };
    RendererPoint top_left = renderer_window_to_game(*renderer, bar_end);
    RendererPoint inside = renderer_window_to_game(*renderer, RendererPoint{ 10.0f, 30.0f });
    test_check(run, top_left.x == 0.0f && top_left.y == 0.0f,
               "the top-left of the scaled image is game pixel 0,0");
    test_check(run, inside.x == 10.0f / FIXED_GAME_SCALE &&
                        inside.y == (30.0f - FIXED_GAME_BAR) / FIXED_GAME_SCALE,
               "window positions convert to game pixels");
}

static void test_sprites(TestRun* run, RendererState* renderer)
{
    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureDescription down_description = { 1, 2, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);
    RendererTextureHandle down = renderer_create_texture(renderer, down_description);

    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    // Top row: the plain texture (2 squares wide), then the same flipped left-right.
    // Second row: the 1x2 texture flipped upside down (green on top).
    RendererSprite plain = {};
    plain.texture = across;
    plain.rect = RendererRect{ 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE };

    RendererSprite flipped = plain;
    flipped.rect.x = 2 * SQUARE_SIZE;
    flipped.flip_x = true;

    RendererSprite upside_down = {};
    upside_down.texture = down;
    upside_down.rect = RendererRect{ 0, SQUARE_SIZE, SQUARE_SIZE, 2 * SQUARE_SIZE };
    upside_down.flip_y = true;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, plain);
    renderer_draw_sprite(renderer, flipped);
    renderer_draw_sprite(renderer, upside_down);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green),
               "a sprite with no source draws the whole texture");
    test_check(run, captured && test_square_is(pixels.data(), 2, 0, green) &&
                        test_square_is(pixels.data(), 3, 0, red),
               "flip_x mirrors left-right");
    test_check(run, captured && test_square_is(pixels.data(), 0, 1, green) &&
                        test_square_is(pixels.data(), 0, 2, red),
               "flip_y mirrors upside down");

    // A quarter turn clockwise around its center (game pixel 32, 32): the 2x1 sprite stands up
    // with its left (red) end on top.
    RendererSprite turned = {};
    turned.texture = across;
    turned.rect = RendererRect{ SQUARE_SIZE, 1.5f * SQUARE_SIZE, 2 * SQUARE_SIZE, SQUARE_SIZE };
    turned.rotation = QUARTER_TURN;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, turned);
    captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t center = WINDOW_SIZE / 2;
    int32_t quarter = (int32_t)SQUARE_SIZE / 2;
    test_check(run, captured && test_pixel_is(pixels.data(), center, center - quarter, red),
               "a quarter turn clockwise puts the left end on top");
    test_check(run, captured && test_pixel_is(pixels.data(), center, center + quarter, green),
               "a quarter turn clockwise puts the right end at the bottom");
    test_check(run, captured && test_pixel_is(pixels.data(), center - (int32_t)SQUARE_SIZE + 2,
                                              center, black),
               "the turned sprite no longer covers its old width");

    // A half turn around the top-left corner swings the square up and to the left of it.
    RendererSprite swung = {};
    swung.texture = across;
    swung.rect = RendererRect{ 2 * SQUARE_SIZE, 2 * SQUARE_SIZE, SQUARE_SIZE, SQUARE_SIZE };
    swung.rotation = HALF_TURN;
    swung.pivot = RendererPoint{ 0.0f, 0.0f };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, swung);
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && !test_square_is(pixels.data(), 1, 1, black) &&
                        test_square_is(pixels.data(), 2, 2, black),
               "the pivot is the center of rotation");

    // Sprites batch with everything else.
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.draw_calls == 1, "flipped and rotated sprites batch normally");

    renderer_destroy_texture(renderer, down);
    renderer_destroy_texture(renderer, across);
}

static bool test_pixel_near(const uint8_t* pixels, int32_t x, int32_t y,
                            float red, float green, float blue)
{
    const uint8_t* pixel = pixels + (y * WINDOW_SIZE + x) * RGBA_BYTES_PER_PIXEL;
    float expected[] = { red, green, blue };
    for (uint32_t channel = 0; channel < RGB_CHANNELS; ++channel)
    {
        int32_t wanted = (int32_t)(expected[channel] * CHANNEL_SCALE + ROUND_UP);
        int32_t difference = (int32_t)pixel[channel] - wanted;
        if (difference > BLEND_TOLERANCE || difference < -BLEND_TOLERANCE)
        {
            return false;
        }
    }

    return true;
}

// Each square is drawn over mid grey with one blend mode; the expected results are worked out
// from the blend formulas.
static void test_blend_modes(TestRun* run, RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererColor grey = { BLEND_GREY, BLEND_GREY, BLEND_GREY };

    renderer_begin_frame(renderer, grey);

    // ALPHA, half see-through red: halfway between grey and red.
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0, 0.5f });

    // ADDITIVE red at full and half alpha: grey plus red, grey plus half red.
    renderer_set_blend_mode(renderer, RendererBlendMode::ADDITIVE);
    renderer_draw_rect(renderer, test_square(1, 0), RendererColor{ 0.5f, 0, 0, 1 });
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 1, 0, 0, 0.25f });

    // MULTIPLY: by (0.5, 1, 1); by black at alpha 0 (no change); by black at half alpha.
    renderer_set_blend_mode(renderer, RendererBlendMode::MULTIPLY);
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 0.5f, 1, 1, 1 });
    renderer_draw_rect(renderer, test_square(1, 1), RendererColor{ 0, 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(2, 1), RendererColor{ 0, 0, 0, 0.5f });

    // A custom shader under MULTIPLY still gets the see-through fix.
    RendererShaderHandle swizzle = test_create_shader(renderer, "swizzle", SWIZZLE_SHADER);
    renderer_set_shader(renderer, swizzle);
    renderer_draw_rect(renderer, test_square(3, 1), RendererColor{ 0, 0, 0, 0 });
    renderer_set_shader(renderer, RendererShaderHandle{});

    // Back to ALPHA: opaque blue replaces the grey.
    renderer_set_blend_mode(renderer, RendererBlendMode::ALPHA);
    renderer_draw_rect(renderer, test_square(0, 2), RendererColor{ 0, 0, 1 });

    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);

    int32_t c = SQUARE_CENTER;
    int32_t s = (int32_t)SQUARE_SIZE;
    test_check(run, captured && test_pixel_near(pixels.data(), c, c, 0.75f, 0.25f, 0.25f),
               "ALPHA blends halfway at half alpha");
    test_check(run, captured && test_pixel_near(pixels.data(), s + c, c, 1.0f, 0.5f, 0.5f),
               "ADDITIVE adds the color");
    test_check(run, captured && test_pixel_near(pixels.data(), 2 * s + c, c, 0.75f, 0.5f, 0.5f),
               "ADDITIVE scales the color by alpha");
    test_check(run, captured && test_pixel_near(pixels.data(), c, s + c, 0.25f, 0.5f, 0.5f),
               "MULTIPLY multiplies by the color");
    test_check(run, captured && test_pixel_near(pixels.data(), s + c, s + c, 0.5f, 0.5f, 0.5f),
               "MULTIPLY with alpha 0 changes nothing");
    test_check(run, captured && test_pixel_near(pixels.data(), 2 * s + c, s + c,
                                                0.25f, 0.25f, 0.25f),
               "MULTIPLY scales the darkening by alpha");
    test_check(run, captured && test_pixel_near(pixels.data(), 3 * s + c, s + c,
                                                0.5f, 0.5f, 0.5f),
               "custom shaders get the MULTIPLY see-through fix");
    test_check(run, captured && test_pixel_near(pixels.data(), c, 2 * s + c, 0.0f, 0.0f, 1.0f),
               "setting ALPHA again draws normally");

    // ALPHA, ADDITIVE, MULTIPLY, MULTIPLY with the custom shader, back to default shader, ALPHA.
    test_check(run, stats.draw_calls == 5,
               "a blend mode change starts a new draw, the same mode doesn't");

    // A new frame starts with ALPHA.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0, 0.5f });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_pixel_near(pixels.data(), c, c, 0.5f, 0.0f, 0.0f),
               "a frame starts with ALPHA blending");

    renderer_destroy_shader(renderer, swizzle);
}

static void test_scissor(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererRect everything = { 0, 0, (float)WINDOW_SIZE, (float)WINDOW_SIZE };

    // A rect over the whole screen, cut down to one square.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_scissor(renderer, test_square(1, 1));
    renderer_draw_rect(renderer, everything, RendererColor{ 1, 0, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 1, 1, red),
               "drawing shows inside the scissor");
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, black) &&
                        test_square_is(pixels.data(), 2, 1, black) &&
                        test_square_is(pixels.data(), 1, 2, black),
               "drawing is cut off outside the scissor");
    int32_t edge = (int32_t)SQUARE_SIZE;
    test_check(run, captured && test_pixel_is(pixels.data(), edge, edge, red) &&
                        test_pixel_is(pixels.data(), edge - 1, edge, black) &&
                        test_pixel_is(pixels.data(), 2 * edge - 1, edge, red) &&
                        test_pixel_is(pixels.data(), 2 * edge, edge, black),
               "the scissor's edges are exact pixels");

    // The scissor stays in screen space under a camera; a rotated sprite is cut too; clearing
    // it lets drawing through again.
    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);
    RendererSprite turned = {};
    turned.texture = across;
    turned.rect = RendererRect{ 0, (float)WINDOW_SIZE / 2 - SQUARE_SIZE,
                                (float)WINDOW_SIZE, 2 * SQUARE_SIZE };
    turned.rotation = QUARTER_TURN;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, RendererCamera{ CAMERA_SPOT, CAMERA_SPOT, CAMERA_ZOOM });
    renderer_set_scissor(renderer, test_square(0, 0));
    renderer_draw_rect(renderer, RendererRect{ CAMERA_SPOT - 100, CAMERA_SPOT - 100, 200, 200 },
                       RendererColor{ 1, 0, 0 });
    renderer_set_screen_space(renderer);
    renderer_set_scissor(renderer, test_square(2, 0));
    renderer_draw_sprite(renderer, turned);
    renderer_clear_scissor(renderer);
    renderer_draw_rect(renderer, test_square(3, 3), RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 1, black),
               "the scissor is in screen space whatever the camera");
    test_check(run, captured && test_square_is(pixels.data(), 2, 0, red) &&
                        test_square_is(pixels.data(), 2, 3, black),
               "a rotated sprite is cut by the scissor too");
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, green),
               "clearing the scissor draws everywhere again");

    // An empty scissor cuts everything; one partly off screen is clamped to it.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_scissor(renderer, RendererRect{ 10, 10, 0, 0 });
    renderer_draw_rect(renderer, everything, RendererColor{ 1, 0, 0 });
    float off_screen = 100.0f;
    renderer_set_scissor(renderer, RendererRect{ -off_screen, -off_screen,
                                                 off_screen + SQUARE_SIZE,
                                                 off_screen + SQUARE_SIZE });
    renderer_draw_rect(renderer, everything, RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green) &&
                        test_square_is(pixels.data(), 1, 1, black),
               "an empty scissor cuts everything, an off-screen one is clamped");

    // Changing the scissor starts a new draw; setting the same one or clearing twice doesn't.
    RendererRect small = { 0, 0, 1, 1 };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_set_scissor(renderer, test_square(0, 0));
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_set_scissor(renderer, test_square(0, 0));
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_clear_scissor(renderer);
    renderer_clear_scissor(renderer);
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 4 && stats.draw_calls == 3,
               "a scissor change starts a new draw, the same scissor doesn't");

    // A new frame starts with no scissor.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, everything, RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, red),
               "a frame starts with no scissor");

    renderer_destroy_texture(renderer, across);
}

static void test_render_targets(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor blue = { 0, 0, CHANNEL_MAX };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererRect whole_target = { 0, 0, (float)TARGET_SIZE, (float)TARGET_SIZE };

    RendererTextureHandle target = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                 TARGET_SIZE);
    test_check(run, target.value != 0, "a render target can be created");

    // Draw into the target (blue with a red top-left square), then draw the target on screen.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0, 0, 1 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_texture(renderer, target, whole_target);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, blue) &&
                        test_square_is(pixels.data(), 1, 1, blue),
               "what is drawn into a target shows when the target is drawn");
    test_check(run, captured && test_square_is(pixels.data(), 2, 0, black) &&
                        test_square_is(pixels.data(), 0, 2, black),
               "drawing into a target doesn't touch the game image");

    // The target keeps its contents into the next frame; scaled up, each target square covers
    // two screen squares.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, target, RendererRect{ 0, 0, 2 * (float)TARGET_SIZE,
                                                          2 * (float)TARGET_SIZE });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 1, 1, red) &&
                        test_square_is(pixels.data(), 2, 2, blue),
               "a target keeps its contents across frames");

    // Inside a target, the camera centers on the target's size and the scissor is in its pixels.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0, 0, 0, 1 });
    renderer_set_camera(renderer, RendererCamera{ CAMERA_SPOT, CAMERA_SPOT, 1.0f });
    RendererRect spot = { CAMERA_SPOT, CAMERA_SPOT, SQUARE_SIZE, SQUARE_SIZE };
    renderer_draw_rect(renderer, spot, RendererColor{ 1, 0, 0 });
    renderer_set_screen_space(renderer);
    renderer_set_scissor(renderer, test_square(1, 0));
    renderer_draw_rect(renderer, whole_target, RendererColor{ 0, 1, 0 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_texture(renderer, target, whole_target);
    renderer_draw_rect(renderer, test_square(3, 3), RendererColor{ 0, 0, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 1, 1, red),
               "the camera in a target centers on the target");
    test_check(run, captured && test_square_is(pixels.data(), 1, 0, green) &&
                        test_square_is(pixels.data(), 0, 0, black),
               "the scissor in a target is in the target's pixels");
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, blue),
               "going back to the game image resets the scissor");

    // A target can't be drawn into itself; the draw is skipped.
    log_info("The next warning is expected: the test draws a render target into itself");
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_draw_texture(renderer, target, whole_target);
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 0, "drawing a target into itself is skipped");

    // See-through drawing into a transparent target comes out premultiplied: PREMULTIPLIED_ALPHA
    // shows it at its real strength, ALPHA would darken it to a quarter.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0, 0, 0, 0 });
    renderer_draw_rect(renderer, whole_target, RendererColor{ 1, 0, 0, 0.5f });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_set_blend_mode(renderer, RendererBlendMode::PREMULTIPLIED_ALPHA);
    renderer_draw_texture(renderer, target, whole_target);
    renderer_set_blend_mode(renderer, RendererBlendMode::ALPHA);
    RendererRect beside = { (float)TARGET_SIZE, 0, (float)TARGET_SIZE, (float)TARGET_SIZE };
    renderer_draw_texture(renderer, target, beside);
    captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t c = SQUARE_CENTER;
    test_check(run, captured && test_pixel_near(pixels.data(), c, c, 0.5f, 0.0f, 0.0f),
               "PREMULTIPLIED_ALPHA draws a see-through target at its real strength");
    test_check(run, captured && test_pixel_near(pixels.data(), TARGET_SIZE + c, c,
                                                0.25f, 0.0f, 0.0f),
               "ALPHA on a see-through target would darken it");

    // Destroying the current target sends later draws back to the game image.
    RendererTextureHandle doomed = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                 TARGET_SIZE);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, doomed);
    renderer_destroy_texture(renderer, doomed);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green),
               "destroying the current target goes back to the game image");

    // A normal texture can't be a target, and a new frame starts on the game image.
    log_info("The next error is expected: the test sets a normal texture as the target");
    RendererTextureDescription plain_description = { 1, 1, &TEST_PIXEL };
    RendererTextureHandle plain = renderer_create_texture(renderer, plain_description);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, plain);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red),
               "a normal texture is refused as a target");
    renderer_destroy_texture(renderer, plain);

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_end_frame(renderer);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 0, 0, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, blue),
               "a frame starts on the game image");

    // Switching targets starts a new draw.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    renderer_set_render_target(renderer, target);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 3,
               "switching targets starts a new draw");

    renderer_destroy_texture(renderer, target);
}
