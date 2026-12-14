#include "core/file.hpp"
#include "core/game.hpp"
#include "core/log.hpp"
#include "input/input.hpp"
#include "memory/arena.hpp"
#include "platform/platform.hpp"
#include "renderer/camera.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shapes.hpp"
#include "ui/font.hpp"

// The tests drive a virtual SDL gamepad, so they include SDL too (the engine only does in
// platform/gamepad_sdl.cpp).
#include <SDL3/SDL.h>

#include <windows.h>
#include <imm.h>

#include <math.h>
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

// The game's two updates: a 120 fps frame (half a fixed step) and three fixed steps.
constexpr uint64_t TEST_GAME_ARENA_SIZE = 4096;
constexpr float TEST_FRAME_SECONDS = 1.0f / 120.0f;
constexpr uint32_t TEST_FIXED_STEPS = 3;
constexpr float TEST_FLOAT_TOLERANCE = 1e-6f;

// DPI changes are faked by sending the window the messages Windows sends when it moves to a
// monitor at 150% and back to 100%.
constexpr UINT TEST_DPI_DEFAULT = 96;
constexpr UINT TEST_DPI_HIGH = 144;
constexpr int32_t TEST_DPI_MOVE = 10;

// Input is faked by sending the window the messages Windows would send.
constexpr int32_t TEST_MOUSE_X = 30;
constexpr int32_t TEST_MOUSE_Y = 20;

// Key messages carry the key's scan code (its physical position) in lparam.
constexpr uint32_t TEST_SCAN_CODE_SHIFT = 16;
constexpr LPARAM TEST_EXTENDED_BIT = 1 << 24;
constexpr uint32_t TEST_SCAN_Q = 0x10;
constexpr uint32_t TEST_SCAN_NUMPAD_8 = 0x48;
constexpr uint32_t TEST_SCAN_CONTROL = 0x1d;
constexpr uint32_t TEST_SCAN_LEFT_SHIFT = 0x2a;
constexpr uint32_t TEST_SCAN_PAUSE = 0x45;

// Typed text, as the UTF-16 code units Windows sends: h, e acute, a tab (not text), an emoji
// (a surrogate pair) and a Chinese character; and the same as UTF-8.
constexpr wchar_t TEST_TYPED[] = { L'h', 0x00e9, L'\t', 0xd83d, 0xde00, 0x4e2d };
constexpr const char* TEST_TYPED_UTF8 = "h\xc3\xa9\xf0\x9f\x98\x80\xe4\xb8\xad";
constexpr uint32_t TEST_TYPED_FLOOD = 300;

// Window sizes asked for in and out of fullscreen.
constexpr int32_t TEST_WINDOWED_WIDTH = 300;
constexpr int32_t TEST_WINDOWED_HEIGHT = 200;
constexpr int32_t TEST_LATER_WIDTH = 320;
constexpr int32_t TEST_LATER_HEIGHT = 240;

// A virtual gamepad's raw axis values (-32768 to 32767), and what they read as.
constexpr Sint16 TEST_AXIS_FULL = 32767;
constexpr Sint16 TEST_AXIS_INSIDE_DEADZONE = 3276;
constexpr Sint16 TEST_AXIS_HALF = 16384;
constexpr float TEST_AXIS_HALF_READ = 0.375f;
constexpr float TEST_AXIS_TOLERANCE = 0.01f;
constexpr float TEST_RUMBLE_LOW = 0.5f;
constexpr float TEST_RUMBLE_HIGH = 1.0f;
constexpr float TEST_RUMBLE_SECONDS = 0.1f;
constexpr Uint16 TEST_RUMBLE_LOW_RAW = 32767;
constexpr Uint16 TEST_RUMBLE_HIGH_RAW = 65535;
constexpr uint32_t TEST_NO_GAMEPAD_INDEX = 7;

// Actions for the action tests, and stick positions below and past the press threshold.
constexpr uint32_t TEST_ACTION_JUMP = 0;
constexpr uint32_t TEST_ACTION_LEFT = 1;
constexpr uint32_t TEST_ACTION_RIGHT = 2;
constexpr float TEST_STICK_LIGHT = 0.3f;
constexpr float TEST_STICK_FAR = 0.8f;
constexpr int32_t TEST_MOUSE_MOVED_X = 5;

// What the virtual gamepad was last asked to rumble.
struct TestRumble
{
    bool called;
    Uint16 low;
    Uint16 high;
};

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

// Smooth texture tests: red next to see-through white (straight filtering would show a pale
// fringe), and a 1-texel black and white checkerboard (mipmaps average it to grey when small).
constexpr uint32_t CLEAR_WHITE_PIXEL = 0x00ffffff;
constexpr uint32_t RED_CLEAR_PIXELS[] = { RED_PIXEL, CLEAR_WHITE_PIXEL };
constexpr int32_t CHECKER_SIZE = 64;
constexpr uint32_t BLACK_PIXEL = 0xff000000;
constexpr uint32_t WHITE_OPAQUE_PIXEL = 0xffffffff;
constexpr int32_t CHECKER_DRAWN_SIZE = 8;
constexpr uint8_t MIDDLE_LOW = 96;
constexpr uint8_t MIDDLE_HIGH = 160;
constexpr uint8_t FRINGE_LIMIT = 8;

// FIT test: a 48x24 game in the 64x64 window scales by 4/3 (INTEGER would use 1).
constexpr int32_t FIT_GAME_WIDTH = 48;
constexpr int32_t FIT_GAME_HEIGHT = 24;
constexpr float FIT_SCALE = 64.0f / 48.0f;
constexpr float FIT_BAR = (64.0f - 24.0f * (64.0f / 48.0f)) / 2.0f;

// Render target tests use a target two squares wide and tall.
constexpr int32_t TARGET_SIZE = 32;

// Every shader the game ships must load. build.bat compiles them; a compile error stops the build.
constexpr const char* SHIPPED_SHADERS[] = {
    "resources/shaders/shimmer.cso",
    "resources/shaders/round_mask.cso",
};

// The test shaders' sources are in tools/test-shaders; build.bat compiles them here.
constexpr const char* RED_SHADER = "obj/test-shaders/red.cso";
constexpr const char* PARAMETER_SHADER = "obj/test-shaders/parameter.cso";
constexpr const char* SWIZZLE_SHADER = "obj/test-shaders/swizzle.cso";
constexpr const char* MASK_SHADER = "obj/test-shaders/mask.cso";
constexpr const char* SHADER_TEXTURE_SHADER = "obj/test-shaders/shader_texture.cso";

// Mesh tests: a quad as two triangles, corners top-left, top-right, bottom-right, bottom-left.
constexpr uint16_t QUAD_INDICES[] = { 0, 1, 2, 0, 2, 3 };
constexpr uint16_t BAD_INDICES[] = { 0, 1, 2, 0, 2, 9 };

// Anti-aliasing tests: a white square turned an eighth of a turn, and how many samples to ask for.
constexpr float EIGHTH_TURN = 0.785398163f;
constexpr uint32_t ANTI_ALIASING_SAMPLES = 4;
constexpr uint32_t IMPOSSIBLE_SAMPLES = 64;
constexpr int32_t RESIZED_WINDOW = 48;
constexpr uint32_t MIN_PARTIAL_PIXELS = 20;

// Texture update tests write blue over part of the red/green texture.
constexpr uint32_t BLUE_PIXEL = 0xffff0000;
constexpr uint32_t BLUE_PIXELS[] = { BLUE_PIXEL, BLUE_PIXEL };

// Gamma tests: half of white's light is 0.5 linear, which sRGB stores as about 188 of 255
// (plain blending on sRGB numbers gives 128).
constexpr uint8_t LINEAR_HALF_LOW = 180;
constexpr uint8_t LINEAR_HALF_HIGH = 195;
constexpr uint8_t SRGB_HALF = 128;
constexpr int32_t ROUNDING = 1;
constexpr uint32_t WHITE_BLACK_ACROSS[] = { 0xffffffff, 0xff000000 };

// Compressed texture tests use single 4x4 blocks built by hand. BC1: two 16-bit 5:6:5 colors
// then 2-bit indices; equal colors and all-zero indices make a solid block.
constexpr uint8_t BC1_RED_BLOCK[] = { 0x00, 0xf8, 0x00, 0xf8, 0, 0, 0, 0 };
constexpr int32_t BLOCK_PIXELS = 4;
constexpr uint32_t BC7_BLOCK_BYTES = 16;
constexpr uint32_t BC7_MODE_6_BITS = 7;
constexpr uint32_t BC7_MODE_6 = 1u << 6;
constexpr uint32_t BC7_CHANNEL_BITS = 7;
constexpr uint32_t BC7_CHANNEL_MAX = 127;
constexpr uint8_t NEARLY_ZERO = 2;

// The mask: white on the left keeps, black on the right cuts.
constexpr uint32_t WHITE_BLACK_PIXELS[] = { 0xffffffff, 0xff000000 };

// Not shader bytecode: the renderer must refuse it.
constexpr uint8_t GARBAGE_BYTECODE[] = {
    'n', 'o', 't', ' ', 'a', ' ', 's', 'h', 'a', 'd', 'e', 'r',
};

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
static void test_game_updates(TestRun* run);
static void test_window_dpi(TestRun* run, const PlatformState& platform);
static void test_window_focus(TestRun* run, PlatformState* platform);
static void test_keys(TestRun* run, PlatformState* platform);
static void test_text_input(TestRun* run, PlatformState* platform);
static void test_cursor(TestRun* run, PlatformState* platform);
static void test_window_icon(TestRun* run, const PlatformState& platform);
static void test_window_modes(TestRun* run, PlatformState* platform, RendererState* renderer);
static void test_gamepads(TestRun* run, PlatformState* platform);
static void test_actions(TestRun* run);
static bool SDLCALL test_virtual_rumble(void* userdata, Uint16 low, Uint16 high);
static bool test_window_covers_monitor(HWND window);
static bool test_client_size_is(HWND window, int32_t width, int32_t height);
static bool test_cursor_clip_is_window(HWND window);
static void test_send_key(HWND window, WPARAM virtual_key, uint32_t scan_code, bool extended,
                          bool down);
static bool test_only_key_down(const PlatformState& platform, PlatformKey key);
static bool test_dpi_changed(HWND window, UINT dpi, int32_t x, int32_t y, SIZE size);
static RendererShaderHandle test_create_shader(RendererState* renderer, const char* path);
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
static void test_smooth_textures(TestRun* run, RendererState* renderer);
static void test_shader_textures(TestRun* run, RendererState* renderer);
static void test_meshes(TestRun* run, RendererState* renderer);
static void test_shapes(TestRun* run, RendererState* renderer);
static bool test_channel_near(uint8_t value, uint8_t wanted);
static void test_texture_updates(TestRun* run, RendererState* renderer);
static void test_write_bits(uint8_t* block, uint32_t* bit, uint32_t value, uint32_t count);
static void test_bc7_solid_block(uint8_t* block, uint32_t red, uint32_t green, uint32_t blue);
static void test_compressed_textures(TestRun* run, RendererState* renderer);
static void test_fit_scaling(TestRun* run,
                             RendererState* renderer,
                             const PlatformState& platform);
static uint32_t test_count_partial_pixels(RendererState* renderer);
static bool test_restart_renderer(RendererState* renderer,
                                  const PlatformState& platform,
                                  uint32_t multisample_count);
static void test_anti_aliasing(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform);
static void test_gamma_correct(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform);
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
    test_smooth_textures(&run, &renderer);
    test_shader_textures(&run, &renderer);
    test_meshes(&run, &renderer);
    test_shapes(&run, &renderer);
    test_texture_updates(&run, &renderer);
    test_compressed_textures(&run, &renderer);
    test_camera_math(&run);
    test_fixed_game_resolution(&run, &renderer, platform);
    test_fit_scaling(&run, &renderer, platform);
    test_anti_aliasing(&run, &renderer, platform);
    test_gamma_correct(&run, &renderer, platform);
    test_font_measure(&run);
    test_arena(&run);
    test_game_updates(&run);
    test_window_dpi(&run, platform);
    test_window_focus(&run, &platform);
    test_keys(&run, &platform);
    test_text_input(&run, &platform);
    test_cursor(&run, &platform);
    test_window_icon(&run, platform);
    test_window_modes(&run, &platform, &renderer);
    test_gamepads(&run, &platform);
    test_actions(&run);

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
    description.pixels = &TEST_PIXEL;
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

// Loads compiled shader bytecode from path and creates the shader. Returns handle 0 if the file
// is missing or the renderer refuses it.
// The per-frame update moves frame time only; the fixed update moves physics only, one whole
// step at a time, and keeps the previous step for blending.
static void test_game_updates(TestRun* run)
{
    GameMemorySizes sizes = {};
    sizes.permanent_arena_size = TEST_GAME_ARENA_SIZE;
    sizes.frame_arena_size = TEST_GAME_ARENA_SIZE;
    sizes.level_arena_size = TEST_GAME_ARENA_SIZE;

    GameState game = {};
    if (!game_init(&game, sizes))
    {
        test_check(run, false, "the game can be created");
        return;
    }

    game_update(&game, TEST_FRAME_SECONDS);
    test_check(run, game.elapsed_seconds == TEST_FRAME_SECONDS,
               "the per-frame update adds the frame's time");
    test_check(run, game.triangle_angle_radians == 0.0f,
               "the per-frame update leaves physics alone");

    for (uint32_t step = 0; step < TEST_FIXED_STEPS; ++step)
    {
        game_fixed_update(&game);
    }

    float expected = (float)TEST_FIXED_STEPS * GAME_FIXED_STEP_SECONDS;
    float previous = (float)(TEST_FIXED_STEPS - 1) * GAME_FIXED_STEP_SECONDS;
    test_check(run, game.elapsed_seconds == TEST_FRAME_SECONDS,
               "the fixed update leaves frame time alone");
    float angle_error = fabsf(game.triangle_angle_radians - expected);
    float previous_error = fabsf(game.previous_triangle_angle_radians - previous);
    test_check(run, angle_error < TEST_FLOAT_TOLERANCE,
               "each fixed update moves physics by one step");
    test_check(run, previous_error < TEST_FLOAT_TOLERANCE,
               "the fixed update keeps the previous step for blending");

    game_shutdown(&game);
}

// The client area is the size asked for, and stays that size in pixels when the window moves to
// a monitor with another DPI (only the borders change).
static void test_window_dpi(TestRun* run, const PlatformState& platform)
{
    HWND window = (HWND)platform.window_handle;
    RECT client = {};
    GetClientRect(window, &client);
    test_check(run, client.right == platform.width && client.bottom == platform.height,
               "the platform's window size matches the client area");
    // Only the height: Windows won't make a window this narrow (64 wide comes out 120).
    test_check(run, client.bottom == WINDOW_SIZE, "the client area is the height asked for");

    RECT window_rect = {};
    GetWindowRect(window, &window_rect);
    SIZE original = { window_rect.right - window_rect.left, window_rect.bottom - window_rect.top };

    RECT expected = { 0, 0, client.right, client.bottom };
    AdjustWindowRectExForDpi(&expected, WS_OVERLAPPEDWINDOW, FALSE, 0, TEST_DPI_HIGH);
    SIZE high = {};
    BOOL answered = (BOOL)SendMessageW(window, WM_GETDPISCALEDSIZE, TEST_DPI_HIGH, (LPARAM)&high);
    test_check(run, answered && high.cx == expected.right - expected.left &&
                    high.cy == expected.bottom - expected.top,
               "at a new DPI the window asks for the size that keeps its client area");
    test_check(run, high.cx > original.cx && high.cy > original.cy,
               "at 150% the borders get thicker");

    int32_t x = window_rect.left + TEST_DPI_MOVE;
    int32_t y = window_rect.top + TEST_DPI_MOVE;
    test_check(run, test_dpi_changed(window, TEST_DPI_HIGH, x, y, high),
               "a DPI change moves and sizes the window to the suggested rect");

    test_check(run, test_dpi_changed(window, TEST_DPI_DEFAULT, window_rect.left, window_rect.top,
                                     original),
               "a DPI change back restores the window");
    GetClientRect(window, &client);
    test_check(run, client.right == platform.width && client.bottom == platform.height,
               "after the DPI changes the client area is its old size");
}

// Losing focus lets go of every key and button but keeps the mouse where it was.
static void test_window_focus(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    SendMessageW(window, WM_SETFOCUS, 0, 0);
    test_check(run, platform_is_focused(*platform), "the window reports gaining focus");

    PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(TEST_MOUSE_X, TEST_MOUSE_Y));
    PostMessageW(window, WM_KEYDOWN, 'A', 0);
    PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(TEST_MOUSE_X, TEST_MOUSE_Y));
    platform_poll_events(platform);
    test_check(run, platform_is_key_down(*platform, PlatformKey::A) &&
                    platform_is_mouse_button_down(*platform, PlatformMouseButton::LEFT),
               "a key and a mouse button are down before focus is lost");

    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    test_check(run, !platform_is_focused(*platform), "the window reports losing focus");
    test_check(run, !platform_is_key_down(*platform, PlatformKey::A) &&
                    !platform_is_mouse_button_down(*platform, PlatformMouseButton::LEFT),
               "losing focus lets go of keys and mouse buttons");
    test_check(run, platform->input.mouse_x == TEST_MOUSE_X &&
                    platform->input.mouse_y == TEST_MOUSE_Y,
               "losing focus keeps the mouse position");
    ReleaseCapture();
}

// Keys go by physical position, apart from the keys that share a scan code; Windows' fake
// Shift presses are ignored; the side mouse buttons are reported; every key has a name.
static void test_keys(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;

    // On a French keyboard the key where US keyboards have Q types A.
    test_send_key(window, 'A', TEST_SCAN_Q, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::Q),
               "a key reads by position: French A is the Q key");
    test_send_key(window, 'A', TEST_SCAN_Q, false, false);
    test_check(run, !platform_is_key_down(*platform, PlatformKey::Q), "letting go reads as up");

    test_send_key(window, VK_UP, TEST_SCAN_NUMPAD_8, true, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::UP),
               "the up arrow is not numpad 8");
    test_send_key(window, VK_UP, TEST_SCAN_NUMPAD_8, true, false);
    test_send_key(window, VK_NUMPAD8, TEST_SCAN_NUMPAD_8, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::NUMPAD_8),
               "numpad 8 is not the up arrow");
    test_send_key(window, VK_NUMPAD8, TEST_SCAN_NUMPAD_8, false, false);

    test_send_key(window, VK_CONTROL, TEST_SCAN_CONTROL, true, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::RIGHT_CONTROL),
               "right Ctrl is apart from left Ctrl");
    test_send_key(window, VK_CONTROL, TEST_SCAN_CONTROL, true, false);

    // With Num Lock on, Windows wraps numpad keys in fake Shift presses with the extended bit.
    test_send_key(window, VK_SHIFT, TEST_SCAN_LEFT_SHIFT, true, true);
    PlatformKey no_key = (PlatformKey)PLATFORM_KEY_COUNT;
    test_check(run, test_only_key_down(*platform, no_key), "fake Shift presses are ignored");

    test_send_key(window, VK_PAUSE, TEST_SCAN_PAUSE, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::PAUSE), "Pause is Pause");
    test_send_key(window, VK_PAUSE, TEST_SCAN_PAUSE, false, false);
    test_send_key(window, VK_NUMLOCK, TEST_SCAN_PAUSE, true, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::NUM_LOCK),
               "Num Lock is Num Lock, though it shares Pause's scan code");
    test_send_key(window, VK_NUMLOCK, TEST_SCAN_PAUSE, true, false);

    // Input made up by programs can lack a scan code; the virtual key is used then.
    test_send_key(window, VK_DELETE, 0, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::DELETE_KEY),
               "a key without a scan code is found by its virtual key");
    test_send_key(window, VK_DELETE, 0, false, false);

    LRESULT result = SendMessageW(window, WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON1), 0);
    test_check(run, result == TRUE &&
                    platform_is_mouse_button_down(*platform, PlatformMouseButton::BACK),
               "the back side button is reported");
    SendMessageW(window, WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON1), 0);
    SendMessageW(window, WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON2), 0);
    test_check(run, platform_is_mouse_button_down(*platform, PlatformMouseButton::FORWARD) &&
                    !platform_is_mouse_button_down(*platform, PlatformMouseButton::BACK),
               "the forward side button is reported");
    SendMessageW(window, WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON2), 0);

    uint32_t unnamed = 0;
    for (uint32_t index = 0; index < PLATFORM_KEY_COUNT; ++index)
    {
        char name[PLATFORM_KEY_NAME_CAPACITY];
        if (!platform_get_key_name((PlatformKey)index, name, sizeof(name)) || name[0] == 0)
        {
            log_info("Key %u has no name", index);
            unnamed += 1;
        }
    }
    test_check(run, unnamed == 0, "every key has a name");
}

// Typed text arrives as UTF-8 only while text input is on, lasts one poll, and the system's input
// tool is on only with it.
static void test_text_input(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    test_check(run, ImmGetContext(window) == nullptr, "the input tool is off while playing");

    PostMessageW(window, WM_CHAR, 'x', 0);
    platform_poll_events(platform);
    test_check(run, platform->input.text_length == 0, "no text is collected while playing");

    platform_set_text_input(platform, true);
    HIMC context = ImmGetContext(window);
    test_check(run, context != nullptr, "the input tool is on with text input");
    ImmReleaseContext(window, context);

    for (wchar_t unit : TEST_TYPED)
    {
        PostMessageW(window, WM_CHAR, unit, 0);
    }
    platform_poll_events(platform);
    test_check(run, strcmp(platform->input.text, TEST_TYPED_UTF8) == 0 &&
                    platform->input.text_length == strlen(TEST_TYPED_UTF8),
               "typed text arrives as UTF-8, with accents, emoji and Chinese, without the tab");

    platform_poll_events(platform);
    test_check(run, platform->input.text_length == 0 && platform->input.text[0] == 0,
               "typed text lasts one poll");

    for (uint32_t index = 0; index < TEST_TYPED_FLOOD; ++index)
    {
        PostMessageW(window, WM_CHAR, 0x00e9, 0);
    }
    platform_poll_events(platform);
    uint32_t length = platform->input.text_length;
    test_check(run, length == PLATFORM_TEXT_CAPACITY - 2 && platform->input.text[length] == 0,
               "too much text in one poll is cut at a whole character");

    platform_set_text_input(platform, false);
    test_check(run, ImmGetContext(window) == nullptr, "the input tool is off again");
}

// The cursor hides over the drawing area, stays inside it while confined and focused, and the
// platform knows when the mouse is over the window.
static void test_cursor(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    LPARAM over_drawing_area = MAKELPARAM(HTCLIENT, WM_MOUSEMOVE);

    // Checked straight after the move: the real cursor is elsewhere, so Windows soon queues a
    // WM_MOUSELEAVE, which the poll at the end takes in.
    SendMessageW(window, WM_MOUSELEAVE, 0, 0);
    SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(TEST_MOUSE_X, TEST_MOUSE_Y));
    test_check(run, platform->input.mouse_in_window, "the mouse is over the window after a move");
    SendMessageW(window, WM_MOUSELEAVE, 0, 0);
    test_check(run, !platform->input.mouse_in_window, "the mouse is outside after it leaves");
    platform_poll_events(platform);

    platform_set_cursor_visible(platform, false);
    LRESULT handled = SendMessageW(window, WM_SETCURSOR, (WPARAM)window, over_drawing_area);
    test_check(run, handled == TRUE && GetCursor() == nullptr,
               "a hidden cursor is not shown over the drawing area");

    platform_set_cursor_visible(platform, true);
    SendMessageW(window, WM_SETCURSOR, (WPARAM)window, over_drawing_area);
    test_check(run, GetCursor() == LoadCursorW(nullptr, IDC_ARROW),
               "a shown cursor is the arrow over the drawing area");

    SendMessageW(window, WM_SETFOCUS, 0, 0);
    platform_set_cursor_confined(platform, true);
    test_check(run, test_cursor_clip_is_window(window),
               "a confined cursor is kept in the drawing area");

    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    test_check(run, !test_cursor_clip_is_window(window), "losing focus lets the cursor go");
    SendMessageW(window, WM_SETFOCUS, 0, 0);
    test_check(run, test_cursor_clip_is_window(window), "regaining focus confines it again");

    platform_set_cursor_confined(platform, false);
    test_check(run, !test_cursor_clip_is_window(window), "unconfining lets the cursor go");
    SendMessageW(window, WM_KILLFOCUS, 0, 0);
}

// Returns whether the cursor is clipped to exactly the window's drawing area.
static bool test_cursor_clip_is_window(HWND window)
{
    RECT area = {};
    GetClientRect(window, &area);
    MapWindowPoints(window, nullptr, (POINT*)&area, 2);

    RECT clip = {};
    GetClipCursor(&clip);
    return clip.left == area.left && clip.top == area.top && clip.right == area.right &&
           clip.bottom == area.bottom;
}

// The window uses the icon linked into the exe (the tests link the game's), big and small.
static void test_window_icon(TestRun* run, const PlatformState& platform)
{
    HWND window = (HWND)platform.window_handle;
    HICON big_icon = (HICON)GetClassLongPtrW(window, GCLP_HICON);
    HICON small_icon = (HICON)GetClassLongPtrW(window, GCLP_HICONSM);
    HICON default_icon = LoadIconW(nullptr, IDI_APPLICATION);
    test_check(run, big_icon != nullptr && big_icon != default_icon,
               "the window has the exe's icon");
    test_check(run, small_icon != nullptr && small_icon != big_icon,
               "the window has a small icon of its own size");
}

// Borderless and exclusive fullscreen cover the monitor without borders; windowed comes back
// to its place and size; sizes asked for in fullscreen apply on return. Exclusive fullscreen is
// only taken while the window is shown and in front, so the hidden test window stays out of it.
static void test_window_modes(TestRun* run, PlatformState* platform, RendererState* renderer)
{
    HWND window = (HWND)platform->window_handle;
    RECT windowed = {};
    GetWindowRect(window, &windowed);
    RECT client = {};
    GetClientRect(window, &client);

    platform_set_window_mode(platform, PlatformWindowMode::BORDERLESS_FULLSCREEN);
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    test_check(run, (style & WS_CAPTION) == 0 && (style & WS_THICKFRAME) == 0,
               "borderless fullscreen has no borders");
    test_check(run, test_window_covers_monitor(window),
               "borderless fullscreen covers the monitor");
    test_check(run, test_client_size_is(window, platform->width, platform->height),
               "the platform's size follows fullscreen");
    test_check(run, !IsWindowVisible(window), "changing the mode doesn't show a hidden window");

    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    RECT back = {};
    GetWindowRect(window, &back);
    test_check(run, EqualRect(&back, &windowed) &&
                    test_client_size_is(window, client.right, client.bottom),
               "windowed comes back to its place and size");
    test_check(run, (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION,
               "windowed has its borders back");

    bool sized = platform_set_window_size(platform, TEST_WINDOWED_WIDTH, TEST_WINDOWED_HEIGHT);
    bool sized_right = test_client_size_is(window, TEST_WINDOWED_WIDTH, TEST_WINDOWED_HEIGHT);
    test_check(run, sized && sized_right, "the windowed size can be set");
    test_check(run, !platform_set_window_size(platform, 0, TEST_WINDOWED_HEIGHT),
               "a size of 0 is refused");

    platform_set_window_mode(platform, PlatformWindowMode::EXCLUSIVE_FULLSCREEN);
    renderer_set_exclusive_fullscreen(renderer, true);
    test_check(run, test_window_covers_monitor(window),
               "exclusive fullscreen's window covers the monitor");
    test_check(run, platform_set_window_size(platform, TEST_LATER_WIDTH, TEST_LATER_HEIGHT) &&
                    test_window_covers_monitor(window),
               "a size set in fullscreen doesn't change fullscreen");

    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f, 1.0f });
    renderer_end_frame(renderer);
    test_check(run, !renderer_is_exclusive_fullscreen(*renderer),
               "a hidden window doesn't take the display");

    renderer_set_exclusive_fullscreen(renderer, false);
    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    test_check(run, test_client_size_is(window, TEST_LATER_WIDTH, TEST_LATER_HEIGHT),
               "back in a window, the size set in fullscreen applies");

    platform_set_window_size(platform, WINDOW_SIZE, WINDOW_SIZE);
    renderer_resize(renderer, WINDOW_SIZE, WINDOW_SIZE);
}

// Returns whether the window exactly covers its monitor.
static bool test_window_covers_monitor(HWND window)
{
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT area = {};
    GetWindowRect(window, &area);
    return EqualRect(&area, &monitor.rcMonitor) != FALSE;
}

// Returns whether the window's drawing area is width x height.
static bool test_client_size_is(HWND window, int32_t width, int32_t height)
{
    RECT client = {};
    GetClientRect(window, &client);
    return client.right == width && client.bottom == height;
}

// A virtual SDL gamepad, attached and removed while running: buttons, sticks with the deadzone,
// triggers, rumble, nothing read while unfocused.
static void test_gamepads(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    SendMessageW(window, WM_SETFOCUS, 0, 0);

    TestRumble rumble = {};
    SDL_VirtualJoystickDesc description = {};
    SDL_INIT_INTERFACE(&description);
    description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    description.naxes = SDL_GAMEPAD_AXIS_COUNT;
    description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    description.name = "pizzabox test gamepad";
    description.userdata = &rumble;
    description.Rumble = test_virtual_rumble;
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
    SDL_Joystick* joystick = id ? SDL_OpenJoystick(id) : nullptr;
    if (!joystick)
    {
        test_check(run, false, "a virtual gamepad can be attached");
        return;
    }

    platform_poll_events(platform);
    const PlatformGamepad& pad = platform->input.gamepads[0];
    test_check(run, pad.connected, "a gamepad connected while running takes slot 0");
    test_check(run, !platform->input.gamepads[1].connected, "the other slots stay empty");

    SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, TEST_AXIS_FULL);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, TEST_AXIS_INSIDE_DEADZONE);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, TEST_AXIS_FULL);
    platform_poll_events(platform);
    test_check(run, platform_is_gamepad_button_down(*platform, 0, PlatformGamepadButton::SOUTH) &&
                    !platform_is_gamepad_button_down(*platform, 0, PlatformGamepadButton::EAST),
               "a gamepad button reads down");
    test_check(run, platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::LEFT_X) == 1.0f,
               "a stick pushed all the way reads 1");
    test_check(run, platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::RIGHT_X) == 0.0f,
               "the other stick, a little off center, is in the deadzone");
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 0);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, TEST_AXIS_HALF);
    platform_poll_events(platform);
    float half = platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::RIGHT_Y);
    test_check(run, fabsf(half - TEST_AXIS_HALF_READ) < TEST_AXIS_TOLERANCE,
               "a stick halfway reads (0.5 - 0.2) / 0.8 past the deadzone");
    float trigger = platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::RIGHT_TRIGGER);
    test_check(run, fabsf(trigger - 1.0f) < TEST_AXIS_TOLERANCE,
               "a trigger pulled all the way reads 1");

    test_check(run, platform_set_gamepad_rumble(platform, 0, TEST_RUMBLE_LOW, TEST_RUMBLE_HIGH,
                                                TEST_RUMBLE_SECONDS) &&
                    rumble.called && rumble.low == TEST_RUMBLE_LOW_RAW &&
                    rumble.high == TEST_RUMBLE_HIGH_RAW,
               "a gamepad rumbles at the strengths asked for");
    test_check(run, !platform_set_gamepad_rumble(platform, 1, TEST_RUMBLE_LOW, TEST_RUMBLE_HIGH,
                                                 TEST_RUMBLE_SECONDS),
               "an empty slot can't rumble");
    test_check(run, !platform_is_gamepad_button_down(*platform, TEST_NO_GAMEPAD_INDEX,
                                                     PlatformGamepadButton::SOUTH),
               "a slot past the last reads nothing");

    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    platform_poll_events(platform);
    test_check(run, pad.connected &&
                    !platform_is_gamepad_button_down(*platform, 0, PlatformGamepadButton::SOUTH) &&
                    platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::LEFT_X) == 0.0f,
               "an unfocused window reads the gamepad as idle");

    SDL_CloseJoystick(joystick);
    SDL_DetachVirtualJoystick(id);
    platform_poll_events(platform);
    test_check(run, !pad.connected, "a removed gamepad leaves its slot");
}

// Actions from made-up platform input: pressed, down and released over frames; keys and gamepad
// buttons on one action; stick directions with partial values; any of several gamepads;
// rebinding; limits; the last device used.
static void test_actions(TestRun* run)
{
    PlatformState platform = {};
    InputState input = {};
    input_bind_key(&input, TEST_ACTION_JUMP, PlatformKey::SPACE);
    input_bind_gamepad_button(&input, TEST_ACTION_JUMP, PlatformGamepadButton::SOUTH);
    input_bind_key(&input, TEST_ACTION_RIGHT, PlatformKey::RIGHT);
    input_bind_gamepad_axis(&input, TEST_ACTION_RIGHT, PlatformGamepadAxis::LEFT_X, 1.0f);
    input_bind_gamepad_axis(&input, TEST_ACTION_LEFT, PlatformGamepadAxis::LEFT_X, -1.0f);

    input_update(&input, platform);
    test_check(run, !input_is_down(input, TEST_ACTION_JUMP), "an action starts up");

    bool* space = &platform.input.key_down[(uint32_t)PlatformKey::SPACE];
    *space = true;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_JUMP) &&
                    input_is_down(input, TEST_ACTION_JUMP) &&
                    input_get_value(input, TEST_ACTION_JUMP) == 1.0f,
               "a bound key presses its action");
    test_check(run, input_get_last_device(input) == InputDevice::KEYBOARD_MOUSE,
               "a key makes the keyboard the last device");

    input_update(&input, platform);
    test_check(run, input_is_down(input, TEST_ACTION_JUMP) &&
                    !input_is_pressed(input, TEST_ACTION_JUMP),
               "a held action is pressed only on its first frame");

    *space = false;
    input_update(&input, platform);
    test_check(run, input_is_released(input, TEST_ACTION_JUMP) &&
                    !input_is_down(input, TEST_ACTION_JUMP),
               "letting go releases the action");

    PlatformGamepad* first = &platform.input.gamepads[0];
    first->connected = true;
    first->button_down[(uint32_t)PlatformGamepadButton::SOUTH] = true;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_JUMP),
               "a bound gamepad button presses the same action");
    test_check(run, input_get_last_device(input) == InputDevice::GAMEPAD,
               "a gamepad button makes the gamepad the last device");
    first->button_down[(uint32_t)PlatformGamepadButton::SOUTH] = false;

    first->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = TEST_STICK_LIGHT;
    input_update(&input, platform);
    test_check(run, input_get_value(input, TEST_ACTION_RIGHT) == TEST_STICK_LIGHT &&
                    !input_is_down(input, TEST_ACTION_RIGHT) &&
                    input_get_value(input, TEST_ACTION_LEFT) == 0.0f,
               "a light push gives a partial value in its direction only");

    first->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = TEST_STICK_FAR;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_RIGHT),
               "a push past the threshold presses the action");
    first->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = 0.0f;

    PlatformGamepad* second = &platform.input.gamepads[1];
    second->connected = true;
    second->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = -TEST_STICK_FAR;
    input_update(&input, platform);
    test_check(run, input_is_down(input, TEST_ACTION_LEFT) &&
                    input_get_value(input, TEST_ACTION_LEFT) == TEST_STICK_FAR,
               "any connected gamepad drives the actions");
    second->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = 0.0f;

    platform.input.mouse_x = TEST_MOUSE_MOVED_X;
    input_update(&input, platform);
    test_check(run, input_get_last_device(input) == InputDevice::KEYBOARD_MOUSE,
               "moving the mouse makes the keyboard and mouse the last device");

    input_clear_action(&input, TEST_ACTION_JUMP);
    *space = true;
    input_update(&input, platform);
    test_check(run, !input_is_down(input, TEST_ACTION_JUMP),
               "a cleared action has no bindings left");
    test_check(run, input.binding_count == 3, "clearing removes only that action's bindings");
    input_bind_key(&input, TEST_ACTION_JUMP, PlatformKey::ENTER);
    platform.input.key_down[(uint32_t)PlatformKey::ENTER] = true;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_JUMP), "a cleared action can be rebound");

    log_info("The next 2 warnings are expected: the tests bind past the limits on purpose");
    test_check(run, !input_bind_key(&input, INPUT_MAX_ACTIONS, PlatformKey::A),
               "an action past the last is refused");
    while (input.binding_count < INPUT_MAX_BINDINGS)
    {
        input_bind_key(&input, TEST_ACTION_LEFT, PlatformKey::A);
    }
    test_check(run, !input_bind_key(&input, TEST_ACTION_LEFT, PlatformKey::A),
               "a binding past the last is refused");
}

// The virtual gamepad's rumble: records the strengths it was given.
static bool SDLCALL test_virtual_rumble(void* userdata, Uint16 low, Uint16 high)
{
    TestRumble* rumble = (TestRumble*)userdata;
    rumble->called = true;
    rumble->low = low;
    rumble->high = high;
    return true;
}

// Sends a key message as Windows would for that key.
static void test_send_key(HWND window, WPARAM virtual_key, uint32_t scan_code, bool extended,
                          bool down)
{
    LPARAM lparam = (LPARAM)scan_code << TEST_SCAN_CODE_SHIFT;
    if (extended)
    {
        lparam |= TEST_EXTENDED_BIT;
    }

    SendMessageW(window, down ? WM_KEYDOWN : WM_KEYUP, virtual_key, lparam);
}

// Returns whether key is down and no other key is. A key past the last one checks that none is.
static bool test_only_key_down(const PlatformState& platform, PlatformKey key)
{
    for (uint32_t index = 0; index < PLATFORM_KEY_COUNT; ++index)
    {
        if (platform.input.key_down[index] != (index == (uint32_t)key))
        {
            return false;
        }
    }
    return true;
}

// Sends WM_DPICHANGED as Windows would, and returns whether the window took the suggested rect.
static bool test_dpi_changed(HWND window, UINT dpi, int32_t x, int32_t y, SIZE size)
{
    RECT suggested = { x, y, x + size.cx, y + size.cy };
    SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&suggested);

    RECT now = {};
    GetWindowRect(window, &now);
    return now.left == suggested.left && now.top == suggested.top &&
           now.right == suggested.right && now.bottom == suggested.bottom;
}

static RendererShaderHandle test_create_shader(RendererState* renderer, const char* path)
{
    std::array<uint8_t, SHADER_FILE_MAX> bytecode = {};
    uint64_t size = 0;

    FILE* file = file_open(path, "rb");
    if (!file)
    {
        log_error("Test shader '%s' is missing; build.bat compiles it", path);
        return {};
    }

    size = fread(bytecode.data(), 1, bytecode.size(), file);
    if (fclose(file) != 0)
    {
        size = 0;
    }

    return renderer_create_shader(renderer, path, bytecode.data(), size);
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
    RendererShaderHandle red = test_create_shader(renderer, RED_SHADER);
    RendererShaderHandle parameter = test_create_shader(renderer, PARAMETER_SHADER);
    RendererShaderHandle swizzle = test_create_shader(renderer, SWIZZLE_SHADER);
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
    RendererShaderHandle red = test_create_shader(renderer, RED_SHADER);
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
    log_info("The next shader errors are expected: the test passes bad bytecode on purpose");
    RendererShaderHandle garbage = renderer_create_shader(renderer, "garbage", GARBAGE_BYTECODE,
                                                          sizeof(GARBAGE_BYTECODE));
    test_check(run, garbage.value == 0, "bytes that aren't shader bytecode return handle 0");

    RendererShaderHandle empty = renderer_create_shader(renderer, "empty", GARBAGE_BYTECODE, 0);
    test_check(run, empty.value == 0, "empty bytecode returns handle 0");

    // A destroyed shader's handle falls back to the default, even after its slot is reused.
    RendererShaderHandle first = test_create_shader(renderer, RED_SHADER);
    renderer_destroy_shader(renderer, first);
    RendererShaderHandle second = test_create_shader(renderer, PARAMETER_SHADER);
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
        RendererShaderHandle shader = test_create_shader(renderer, RED_SHADER);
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
        RendererShaderHandle shader = test_create_shader(renderer, path);
        test_check(run, shader.value != 0, "a shipped shader loads");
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
    RendererShaderHandle swizzle = test_create_shader(renderer, SWIZZLE_SHADER);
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

static void test_smooth_textures(TestRun* run, RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    // The 2x1 red/green texture stretched to 64x16, once PIXEL and once SMOOTH.
    RendererTextureDescription crisp_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureDescription smooth_description = { 2, 1, RED_GREEN_PIXELS };
    smooth_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle crisp = renderer_create_texture(renderer, crisp_description);
    RendererTextureHandle smooth = renderer_create_texture(renderer, smooth_description);
    test_check(run, crisp.value != 0 && smooth.value != 0, "PIXEL and SMOOTH textures create");

    float half = (float)WINDOW_SIZE / 2.0f;
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, crisp, RendererRect{ 0, 0, (float)WINDOW_SIZE, SQUARE_SIZE });
    renderer_draw_texture(renderer, smooth,
                          RendererRect{ 0, SQUARE_SIZE, (float)WINDOW_SIZE, SQUARE_SIZE });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t middle = (int32_t)half;
    int32_t crisp_row = SQUARE_CENTER;
    int32_t smooth_row = (int32_t)SQUARE_SIZE + SQUARE_CENTER;
    test_check(run, captured && test_pixel_is(pixels.data(), middle - 1, crisp_row,
                                              TestColor{ CHANNEL_MAX, 0, 0 }) &&
                        test_pixel_is(pixels.data(), middle, crisp_row,
                                      TestColor{ 0, CHANNEL_MAX, 0 }),
               "a PIXEL texture keeps a hard edge when stretched");

    int32_t blend_index = smooth_row * WINDOW_SIZE + middle;
    const uint8_t* blend = pixels.data() + blend_index * RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && blend[0] > MIDDLE_LOW && blend[0] < MIDDLE_HIGH &&
                        blend[1] > MIDDLE_LOW && blend[1] < MIDDLE_HIGH,
               "a SMOOTH texture blends between texels when stretched");
    test_check(run, captured && test_pixel_is(pixels.data(), 0, smooth_row,
                                              TestColor{ CHANNEL_MAX, 0, 0 }),
               "a SMOOTH texture keeps its own colors away from the blend");

    // Red beside see-through white, SMOOTH, stretched over black: the edge fades red to black
    // with no pale fringe (green and blue stay near 0).
    RendererTextureDescription edge_description = { 2, 1, RED_CLEAR_PIXELS };
    edge_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle edge = renderer_create_texture(renderer, edge_description);

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, edge, RendererRect{ 0, 0, (float)WINDOW_SIZE, SQUARE_SIZE });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    const uint8_t* fringe = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + middle) *
                                                RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && fringe[0] > MIDDLE_LOW && fringe[1] < FRINGE_LIMIT &&
                        fringe[2] < FRINGE_LIMIT,
               "SMOOTH textures fade see-through edges without a pale fringe");

    // A 1-texel checkerboard drawn 8 times smaller: mipmaps average it to grey; PIXEL picks
    // single texels, pure black or white.
    std::array<uint32_t, CHECKER_SIZE * CHECKER_SIZE> checker = {};
    for (int32_t y = 0; y < CHECKER_SIZE; ++y)
    {
        for (int32_t x = 0; x < CHECKER_SIZE; ++x)
        {
            checker[y * CHECKER_SIZE + x] = ((x + y) % 2 == 0) ? BLACK_PIXEL : WHITE_OPAQUE_PIXEL;
        }
    }

    RendererTextureDescription checker_description = { CHECKER_SIZE, CHECKER_SIZE,
                                                       checker.data() };
    RendererTextureHandle checker_crisp = renderer_create_texture(renderer, checker_description);
    checker_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle checker_smooth = renderer_create_texture(renderer, checker_description);

    float small = (float)CHECKER_DRAWN_SIZE;
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, checker_crisp, RendererRect{ 0, 0, small, small });
    renderer_draw_texture(renderer, checker_smooth, RendererRect{ small, 0, small, small });
    captured = test_capture(renderer, pixels.data(), pixels.size());

    const uint8_t* picked = pixels.data() + (2 * WINDOW_SIZE + 2) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* averaged = pixels.data() + (2 * WINDOW_SIZE + CHECKER_DRAWN_SIZE + 2) *
                                                  RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && (picked[0] == 0 || picked[0] == CHANNEL_MAX),
               "a PIXEL texture drawn small shows single texels");
    test_check(run, captured && averaged[0] > MIDDLE_LOW && averaged[0] < MIDDLE_HIGH,
               "a SMOOTH texture drawn small is averaged by its mipmaps");

    // PIXEL and SMOOTH textures batch together.
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.draw_calls == 1, "PIXEL and SMOOTH textures share a draw");

    renderer_destroy_texture(renderer, checker_smooth);
    renderer_destroy_texture(renderer, checker_crisp);
    renderer_destroy_texture(renderer, edge);
    renderer_destroy_texture(renderer, smooth);
    renderer_destroy_texture(renderer, crisp);
}

// Restarts the renderer with a 48x24 game in FIT mode: it scales by 4/3 to fill the width.
static void test_fit_scaling(TestRun* run, RendererState* renderer, const PlatformState& platform)
{
    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.game_width = FIT_GAME_WIDTH;
    description.game_height = FIT_GAME_HEIGHT;
    description.scale_mode = RendererScaleMode::FIT;

    bool started = renderer_init(renderer, description);
    test_check(run, started, "the renderer starts in FIT mode");
    if (!started)
    {
        return;
    }

    RendererPoint top_left = renderer_window_to_game(*renderer, RendererPoint{ 0.0f, FIT_BAR });
    RendererPoint bottom_right = renderer_window_to_game(
        *renderer, RendererPoint{ (float)WINDOW_SIZE, FIT_BAR + FIT_GAME_HEIGHT * FIT_SCALE });
    test_check(run, top_left.x == 0.0f && top_left.y == 0.0f,
               "FIT puts the game image's corner at the top of the bars");
    test_check(run, bottom_right.x == (float)FIT_GAME_WIDTH &&
                        bottom_right.y == (float)FIT_GAME_HEIGHT,
               "FIT scales the game image to fill the window's width");

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, RendererRect{ 0, 0, 8, 8 }, RendererColor{ 1, 0, 0 });
    renderer_end_frame(renderer);
    test_check(run, !renderer_is_device_lost(*renderer), "FIT frames draw and present");
}

static void test_shader_textures(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor blue = { 0, 0, CHANNEL_MAX };
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    RendererShaderHandle mask_shader = test_create_shader(renderer, MASK_SHADER);
    RendererShaderHandle show_shader = test_create_shader(renderer, SHADER_TEXTURE_SHADER);
    RendererTextureDescription mask_description = { 2, 1, WHITE_BLACK_PIXELS };
    RendererTextureHandle mask = renderer_create_texture(renderer, mask_description);
    test_check(run, mask_shader.value != 0 && show_shader.value != 0 && mask.value != 0,
               "shader texture test assets load");

    // A red rect two squares wide, cut by the mask: the left square stays, the right is cut.
    RendererRect two_squares = { 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 1 });
    renderer_set_shader(renderer, mask_shader);
    renderer_set_shader_textures(renderer, &mask, 1);
    renderer_draw_rect(renderer, two_squares, RendererColor{ 1, 0, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, blue),
               "a shader can mask with a shader texture");

    // Shader texture 1, SMOOTH red beside see-through white, shown directly: a fringe-free fade.
    RendererTextureDescription edge_description = { 2, 1, RED_CLEAR_PIXELS };
    edge_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle edge = renderer_create_texture(renderer, edge_description);
    RendererTextureHandle second_only[] = { RendererTextureHandle{}, edge };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, show_shader);
    renderer_set_shader_textures(renderer, second_only, 2);
    renderer_draw_rect(renderer, RendererRect{ 0, 0, (float)WINDOW_SIZE, SQUARE_SIZE },
                       RendererColor{ 1, 1, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    int32_t middle = WINDOW_SIZE / 2;
    const uint8_t* fade = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + middle) *
                                              RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && test_pixel_is(pixels.data(), 0, SQUARE_CENTER, red) &&
                        fade[0] > MIDDLE_LOW && fade[1] < FRINGE_LIMIT && fade[2] < FRINGE_LIMIT,
               "a SMOOTH shader texture reads back as straight alpha without a fringe");

    // A render target as a shader texture (a light map, say): drawn green, then shown.
    RendererTextureHandle light = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                TARGET_SIZE);
    RendererTextureHandle light_second[] = { RendererTextureHandle{}, light };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, light);
    renderer_clear(renderer, RendererColor{ 0, 1, 0 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_set_shader(renderer, show_shader);
    renderer_set_shader_textures(renderer, light_second, 2);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green),
               "a render target works as a shader texture");

    // The same textures again don't split the batch; different ones do.
    RendererRect small = { 0, 0, 1, 1 };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, mask_shader);
    renderer_set_shader_textures(renderer, &mask, 1);
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_set_shader_textures(renderer, &mask, 1);
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_set_shader_textures(renderer, &edge, 1);
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 2,
               "a shader texture change starts a new draw, the same textures don't");

    // A frame starts with no shader textures: the mask shader then cuts everything.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 1 });
    renderer_set_shader(renderer, mask_shader);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, blue),
               "a frame starts with no shader textures");

    // Destroying a shader texture in use draws what was recorded with it first.
    RendererTextureHandle doomed = renderer_create_texture(renderer, mask_description);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 1 });
    renderer_set_shader(renderer, mask_shader);
    renderer_set_shader_textures(renderer, &doomed, 1);
    renderer_draw_rect(renderer, two_squares, RendererColor{ 1, 0, 0 });
    renderer_destroy_texture(renderer, doomed);
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 0, 1, blue),
               "destroying a shader texture in use draws earlier quads with it first");

    // The render target being drawn into can't also be read; it is left out with a warning.
    log_info("The next warning is expected: the test reads the target it draws into");
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, light);
    renderer_set_shader(renderer, show_shader);
    renderer_set_shader_textures(renderer, light_second, 2);
    renderer_draw_rect(renderer, small, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    test_check(run, !renderer_is_device_lost(*renderer),
               "reading the target being drawn into is skipped safely");

    renderer_destroy_texture(renderer, light);
    renderer_destroy_texture(renderer, edge);
    renderer_destroy_texture(renderer, mask);
    renderer_destroy_shader(renderer, show_shader);
    renderer_destroy_shader(renderer, mask_shader);
}

static void test_meshes(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    uint32_t quad_index_count = sizeof(QUAD_INDICES) / sizeof(QUAD_INDICES[0]);

    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);

    // A textured quad two squares wide: red half, green half.
    float wide = 2 * SQUARE_SIZE;
    RendererVertex textured[] = {
        { 0, 0, 0, 0 },
        { wide, 0, 1, 0 },
        { wide, SQUARE_SIZE, 1, 1 },
        { 0, SQUARE_SIZE, 0, 1 },
    };

    // An untextured quad on the second row, red on the left fading to blue on the right.
    RendererColor left = { 1, 0, 0 };
    RendererColor right = { 0, 0, 1 };
    float row = SQUARE_SIZE;
    float full = (float)WINDOW_SIZE;
    RendererVertex fading[] = {
        { 0, row, 0, 0, left },
        { full, row, 0, 0, right },
        { full, row + SQUARE_SIZE, 0, 0, right },
        { 0, row + SQUARE_SIZE, 0, 0, left },
    };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_mesh(renderer, across, textured, 4, QUAD_INDICES, quad_index_count);
    renderer_draw_mesh(renderer, RendererTextureHandle{}, fading, 4, QUAD_INDICES,
                       quad_index_count);
    renderer_draw_rect(renderer, test_square(3, 3), RendererColor{ 0, 1, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green) &&
                        test_square_is(pixels.data(), 2, 0, black),
               "a textured mesh draws its texture where its vertices say");

    int32_t middle = WINDOW_SIZE / 2;
    int32_t fading_row = (int32_t)row + SQUARE_CENTER;
    const uint8_t* mixed = pixels.data() + (fading_row * WINDOW_SIZE + middle) *
                                               RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && mixed[0] > MIDDLE_LOW && mixed[0] < MIDDLE_HIGH &&
                        mixed[2] > MIDDLE_LOW && mixed[2] < MIDDLE_HIGH && mixed[1] == 0,
               "vertex colors blend across an untextured mesh");
    test_check(run, stats.draw_calls == 1, "meshes batch with other quads");

    // A bad index skips its triangle only: the top-right half of the quad stays.
    log_info("The next warning is expected: the test gives a mesh a bad index");
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_mesh(renderer, across, textured, 4, BAD_INDICES, quad_index_count);
    renderer_end_frame(renderer);
    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "a triangle with a bad index is skipped, the rest drawn");

    // The camera applies to meshes like everything else.
    RendererVertex spot[] = {
        { CAMERA_SPOT, CAMERA_SPOT, 0, 0, left },
        { CAMERA_SPOT + SQUARE_SIZE, CAMERA_SPOT, 0, 0, left },
        { CAMERA_SPOT + SQUARE_SIZE, CAMERA_SPOT + SQUARE_SIZE, 0, 0, left },
        { CAMERA_SPOT, CAMERA_SPOT + SQUARE_SIZE, 0, 0, left },
    };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, RendererCamera{ CAMERA_SPOT, CAMERA_SPOT, 1.0f });
    renderer_draw_mesh(renderer, RendererTextureHandle{}, spot, 4, QUAD_INDICES,
                       quad_index_count);
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 2, 2, red),
               "the camera applies to meshes");

    // An invalid texture draws nothing.
    RendererTextureHandle stale = across;
    renderer_destroy_texture(renderer, across);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_mesh(renderer, stale, textured, 4, QUAD_INDICES, quad_index_count);
    renderer_end_frame(renderer);
    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 0, "a mesh with an invalid texture draws nothing");
}

// Draws a white square turned an eighth of a turn on black and counts pixels that are neither
// black nor white: the partly covered edge pixels anti-aliasing makes.
static uint32_t test_count_partial_pixels(RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererTextureDescription white_description = { 1, 1, &WHITE_OPAQUE_PIXEL };
    RendererTextureHandle white = renderer_create_texture(renderer, white_description);

    RendererSprite turned = {};
    turned.texture = white;
    turned.rect = RendererRect{ 16, 16, 32, 32 };
    turned.rotation = EIGHTH_TURN;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, turned);
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);
    renderer_destroy_texture(renderer, white);

    uint32_t partial = 0;
    for (int32_t index = 0; captured && index < width * height; ++index)
    {
        uint8_t value = pixels[index * RGBA_BYTES_PER_PIXEL];
        if (value != 0 && value != CHANNEL_MAX)
        {
            partial += 1;
        }
    }

    return partial;
}

static bool test_restart_renderer(RendererState* renderer,
                                  const PlatformState& platform,
                                  uint32_t multisample_count)
{
    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.multisample_count = multisample_count;
    return renderer_init(renderer, description);
}

static void test_anti_aliasing(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform)
{
    bool started = test_restart_renderer(renderer, platform, 1);
    uint32_t partial_without = started ? test_count_partial_pixels(renderer) : 0;
    test_check(run, started && partial_without == 0,
               "without anti-aliasing, a turned square's edge pixels are all or nothing");

    started = test_restart_renderer(renderer, platform, ANTI_ALIASING_SAMPLES);
    uint32_t partial_with = started ? test_count_partial_pixels(renderer) : 0;
    test_check(run, started && partial_with >= MIN_PARTIAL_PIXELS,
               "with anti-aliasing, a turned square's edges are smoothed");

    // The anti-aliased image follows the window when there is no fixed game size.
    bool resized = started && renderer_resize(renderer, RESIZED_WINDOW, RESIZED_WINDOW);
    int32_t game_width = 0;
    int32_t game_height = 0;
    if (resized)
    {
        renderer_get_game_size(*renderer, &game_width, &game_height);
    }
    test_check(run, resized && game_width == RESIZED_WINDOW && game_height == RESIZED_WINDOW &&
                        test_count_partial_pixels(renderer) >= MIN_PARTIAL_PIXELS,
               "an anti-aliased game image follows a window resize");

    log_info("The next warning is expected: the test asks for more anti-aliasing than exists");
    started = test_restart_renderer(renderer, platform, IMPOSSIBLE_SAMPLES);
    test_check(run, started && test_count_partial_pixels(renderer) == 0,
               "an impossible anti-aliasing count falls back to none");
}

static void test_shapes(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererColor red_color = { 1, 0, 0 };
    RendererColor green_color = { 0, 1, 0 };
    float thickness = 2.0f;

    // Top half: a horizontal line along y = 4, a diagonal across the first square, and an
    // outlined square. Bottom half: a filled circle and a ring.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    shapes_draw_line(renderer, RendererPoint{ 16, 4 }, RendererPoint{ 48, 4 }, thickness,
                     red_color);
    shapes_draw_line(renderer, RendererPoint{ 0, 0 }, RendererPoint{ 16, 16 }, thickness,
                     green_color);
    shapes_draw_rect_outline(renderer, RendererRect{ 48, 0, 16, 16 }, thickness, red_color);
    shapes_draw_circle(renderer, RendererPoint{ 16, 48 }, 10, green_color);
    shapes_draw_circle_outline(renderer, RendererPoint{ 48, 48 }, 12, thickness, red_color);
    shapes_draw_line(renderer, RendererPoint{ 5, 5 }, RendererPoint{ 5, 5 }, thickness, red_color);
    shapes_draw_circle(renderer, RendererPoint{ 5, 5 }, 0, red_color);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);

    test_check(run, captured && test_pixel_is(pixels.data(), 30, 4, red) &&
                        test_pixel_is(pixels.data(), 30, 1, black) &&
                        test_pixel_is(pixels.data(), 30, 7, black),
               "a line covers its thickness and no more");
    test_check(run, captured && test_pixel_is(pixels.data(), 8, 8, green) &&
                        test_pixel_is(pixels.data(), 12, 3, black),
               "a diagonal line runs corner to corner");
    test_check(run, captured && test_pixel_is(pixels.data(), 48, 8, red) &&
                        test_pixel_is(pixels.data(), 63, 8, red) &&
                        test_pixel_is(pixels.data(), 56, 0, red) &&
                        test_pixel_is(pixels.data(), 56, 15, red) &&
                        test_pixel_is(pixels.data(), 56, 8, black),
               "a rect outline draws the border and leaves the inside");
    test_check(run, captured && test_pixel_is(pixels.data(), 16, 48, green) &&
                        test_pixel_is(pixels.data(), 16, 40, green) &&
                        test_pixel_is(pixels.data(), 4, 36, black),
               "a filled circle covers its inside and not the corners");
    test_check(run, captured && test_pixel_is(pixels.data(), 48, 37, red) &&
                        test_pixel_is(pixels.data(), 48, 48, black) &&
                        test_pixel_is(pixels.data(), 48, 32, black),
               "a ring draws its band and leaves the middle and outside");
    test_check(run, stats.draw_calls == 1, "shapes batch with each other");
}

static void test_texture_updates(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor blue = { 0, 0, CHANNEL_MAX };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererRect first_row = { 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE };
    RendererRect second_row = { 0, SQUARE_SIZE, 2 * SQUARE_SIZE, SQUARE_SIZE };

    RendererTextureDescription description = { 2, 1, RED_GREEN_PIXELS };
    description.updatable = true;
    RendererTextureHandle canvas = renderer_create_texture(renderer, description);
    test_check(run, canvas.value != 0, "an updatable texture can be created");

    // Drawn, then its left texel turned blue, then drawn again in the same frame: the first draw
    // keeps the old pixels, the second shows the new one, the right texel is untouched.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, canvas, first_row);
    bool updated = renderer_update_texture(renderer, canvas, 0, 0, 1, 1, BLUE_PIXELS);
    renderer_draw_texture(renderer, canvas, second_row);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, updated, "an updatable texture can be updated");
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green),
               "quads drawn before an update keep the old pixels");
    test_check(run, captured && test_square_is(pixels.data(), 0, 1, blue) &&
                        test_square_is(pixels.data(), 1, 1, green),
               "quads drawn after an update show the new pixels, only in the region");

    // The whole texture at once; then the change lasts into later frames.
    updated = renderer_update_texture(renderer, canvas, 0, 0, 2, 1, BLUE_PIXELS);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, canvas, first_row);
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, updated && captured && test_square_is(pixels.data(), 0, 0, blue) &&
                        test_square_is(pixels.data(), 1, 0, blue),
               "a whole-texture update lasts into later frames");

    // A SMOOTH updatable texture: the new pixels show (premultiplied, with mipmaps remade).
    RendererTextureDescription smooth_description = { 2, 1, RED_GREEN_PIXELS };
    smooth_description.filter = RendererTextureFilter::SMOOTH;
    smooth_description.updatable = true;
    RendererTextureHandle smooth = renderer_create_texture(renderer, smooth_description);
    updated = renderer_update_texture(renderer, smooth, 0, 0, 2, 1, BLUE_PIXELS);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, smooth, first_row);
    renderer_draw_texture(renderer, smooth, RendererRect{ 0, 2 * SQUARE_SIZE, 2, 2 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    const uint8_t* small = pixels.data() + (2 * (int32_t)SQUARE_SIZE * WINDOW_SIZE) *
                                               RGBA_BYTES_PER_PIXEL;
    test_check(run, updated && captured && test_square_is(pixels.data(), 0, 0, blue) &&
                        small[2] == CHANNEL_MAX && small[0] == 0,
               "a SMOOTH texture's update shows, mipmaps included");

    // Refusals: a texture that isn't updatable, a region outside the texture.
    log_info("The next errors are expected: the test makes updates that must be refused");
    RendererTextureDescription fixed_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle fixed = renderer_create_texture(renderer, fixed_description);
    test_check(run, !renderer_update_texture(renderer, fixed, 0, 0, 1, 1, BLUE_PIXELS),
               "a texture that isn't updatable refuses updates");
    test_check(run, !renderer_update_texture(renderer, canvas, 1, 0, 2, 1, BLUE_PIXELS) &&
                        !renderer_update_texture(renderer, canvas, -1, 0, 1, 1, BLUE_PIXELS),
               "an update outside the texture is refused");

    renderer_destroy_texture(renderer, fixed);
    renderer_destroy_texture(renderer, smooth);
    renderer_destroy_texture(renderer, canvas);
}

static bool test_channel_near(uint8_t value, uint8_t wanted)
{
    int32_t difference = (int32_t)value - (int32_t)wanted;
    return difference >= -ROUNDING && difference <= ROUNDING;
}

static void test_gamma_correct(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform)
{
    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.gamma_correct = true;
    description.multisample_count = ANTI_ALIASING_SAMPLES;

    bool started = renderer_init(renderer, description);
    test_check(run, started, "the renderer starts with gamma correction and anti-aliasing");
    if (!started)
    {
        return;
    }

    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);
    RendererTextureDescription ramp_description = { 2, 1, WHITE_BLACK_ACROSS };
    ramp_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle ramp = renderer_create_texture(renderer, ramp_description);
    RendererTextureHandle target = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                 TARGET_SIZE);

    // Into a render target: an opaque mid grey, read back through it later.
    renderer_begin_frame(renderer, RendererColor{ 0.5f, 0.5f, 0.5f });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0.5f, 0.5f, 0.5f });
    renderer_set_render_target(renderer, RendererTextureHandle{});

    // Row 0: the red/green texture (opaque) and half-transparent white over black.
    // Row 1: an opaque grey vertex color, the grey render target.
    // Row 2: the SMOOTH white-to-black ramp across the whole width.
    // Row 3: the clear color shows.
    renderer_draw_texture(renderer, across, RendererRect{ 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE });
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 1, 1, 1, 0.5f });
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 0.5f, 0.5f, 0.5f });
    renderer_draw_texture(renderer, target, test_square(1, 1));
    RendererRect ramp_row = { 0, 2 * SQUARE_SIZE, (float)WINDOW_SIZE, SQUARE_SIZE };
    renderer_draw_texture(renderer, ramp, ramp_row);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t size = (int32_t)SQUARE_SIZE;
    const uint8_t* half_white = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + 2 * size +
                                                 SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* grey = pixels.data() + ((size + SQUARE_CENTER) * WINDOW_SIZE + SQUARE_CENTER) *
                                              RGBA_BYTES_PER_PIXEL;
    const uint8_t* target_grey = pixels.data() + ((size + SQUARE_CENTER) * WINDOW_SIZE + size +
                                                  SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* ramp_middle = pixels.data() + ((2 * size + SQUARE_CENTER) * WINDOW_SIZE +
                                                  WINDOW_SIZE / 2 - 1) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* clear = pixels.data() + ((3 * size + SQUARE_CENTER) * WINDOW_SIZE +
                                            SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;

    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green),
               "with gamma correction, opaque texture colors are unchanged");
    test_check(run, captured && test_channel_near(grey[0], SRGB_HALF) &&
                        test_channel_near(clear[0], SRGB_HALF) &&
                        test_channel_near(target_grey[0], SRGB_HALF),
               "with gamma correction, vertex, clear and render target colors are unchanged");
    test_check(run, captured && half_white[0] >= LINEAR_HALF_LOW &&
                        half_white[0] <= LINEAR_HALF_HIGH,
               "with gamma correction, half-transparent white is half the light, not 128");
    test_check(run, captured && ramp_middle[0] >= LINEAR_HALF_LOW - 8 &&
                        ramp_middle[0] <= LINEAR_HALF_HIGH,
               "with gamma correction, SMOOTH filtering blends light, not sRGB numbers");

    renderer_destroy_texture(renderer, target);
    renderer_destroy_texture(renderer, ramp);
    renderer_destroy_texture(renderer, across);
}

// Writes the low count bits of value into block from bit onward, lowest bit first (BC7's order).
static void test_write_bits(uint8_t* block, uint32_t* bit, uint32_t value, uint32_t count)
{
    for (uint32_t index = 0; index < count; ++index)
    {
        if ((value >> index) & 1u)
        {
            block[*bit / 8] |= (uint8_t)(1u << (*bit % 8));
        }
        *bit += 1;
    }
}

// A solid opaque BC7 block in mode 6: two equal endpoints of 7-bit channels plus a shared low bit
// (1 here, so 0 comes out as 1 of 255), and all indices 0 (the bits left at 0).
static void test_bc7_solid_block(uint8_t* block, uint32_t red, uint32_t green, uint32_t blue)
{
    uint32_t bit = 0;
    test_write_bits(block, &bit, BC7_MODE_6, BC7_MODE_6_BITS);
    uint32_t channels[] = { red, green, blue, BC7_CHANNEL_MAX };
    for (uint32_t channel : channels)
    {
        test_write_bits(block, &bit, channel, BC7_CHANNEL_BITS);
        test_write_bits(block, &bit, channel, BC7_CHANNEL_BITS);
    }
    test_write_bits(block, &bit, 1, 1);
    test_write_bits(block, &bit, 1, 1);
}

static void test_compressed_textures(TestRun* run, RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    RendererTextureDescription bc1_description = { BLOCK_PIXELS, BLOCK_PIXELS, BC1_RED_BLOCK };
    bc1_description.format = RendererTextureFormat::BC1;
    RendererTextureHandle bc1 = renderer_create_texture(renderer, bc1_description);

    // Two BC7 levels: red at 4x4, green at 2x2 (still one block).
    uint8_t bc7_levels[2 * BC7_BLOCK_BYTES] = {};
    test_bc7_solid_block(bc7_levels, BC7_CHANNEL_MAX, 0, 0);
    test_bc7_solid_block(bc7_levels + BC7_BLOCK_BYTES, 0, BC7_CHANNEL_MAX, 0);
    RendererTextureDescription bc7_description = { BLOCK_PIXELS, BLOCK_PIXELS, bc7_levels };
    bc7_description.format = RendererTextureFormat::BC7;
    bc7_description.filter = RendererTextureFilter::SMOOTH;
    bc7_description.mip_levels = 2;
    RendererTextureHandle bc7 = renderer_create_texture(renderer, bc7_description);
    test_check(run, bc1.value != 0 && bc7.value != 0, "BC1 and BC7 textures create");

    // BC1 and BC7 drawn a square big (top level); BC7 drawn 2x2 pixels (its second level).
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, bc1, test_square(0, 0));
    renderer_draw_texture(renderer, bc7, test_square(1, 0));
    renderer_draw_texture(renderer, bc7, RendererRect{ 0, 2 * SQUARE_SIZE, 2, 2 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    const uint8_t* bc7_big = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + (int32_t)SQUARE_SIZE +
                                              SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* bc7_small = pixels.data() + (2 * (int32_t)SQUARE_SIZE * WINDOW_SIZE) *
                                                   RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && test_square_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, 0, 0 }),
               "a BC1 block decodes to its color");
    test_check(run, captured && bc7_big[0] == CHANNEL_MAX && bc7_big[1] <= NEARLY_ZERO &&
                        bc7_big[2] <= NEARLY_ZERO,
               "a BC7 block decodes to its color");
    test_check(run, captured && bc7_small[1] >= CHANNEL_MAX - NEARLY_ZERO &&
                        bc7_small[0] <= NEARLY_ZERO,
               "a compressed texture's own mip levels are used when it is drawn small");

    // Refusals: a size that isn't whole blocks, updatable, mip levels on RGBA8.
    log_info("The next errors are expected: the test makes compressed textures that are refused");
    RendererTextureDescription odd = bc1_description;
    odd.width = BLOCK_PIXELS + 2;
    RendererTextureDescription changing = bc1_description;
    changing.updatable = true;
    RendererTextureDescription plain_levels = { 2, 1, RED_GREEN_PIXELS };
    plain_levels.mip_levels = 2;
    test_check(run, renderer_create_texture(renderer, odd).value == 0 &&
                        renderer_create_texture(renderer, changing).value == 0 &&
                        renderer_create_texture(renderer, plain_levels).value == 0,
               "bad compressed textures are refused");

    renderer_destroy_texture(renderer, bc7);
    renderer_destroy_texture(renderer, bc1);
}
