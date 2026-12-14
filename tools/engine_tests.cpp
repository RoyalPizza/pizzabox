#include "core/log.hpp"
#include "memory/arena.hpp"
#include "platform/platform.hpp"
#include "renderer/renderer.hpp"
#include "ui/font.hpp"

#include <stdint.h>

// Engine checks that need no screen: each test logs its failures and the program exits non-zero
// if any failed. The window is created hidden. Usage: engine_tests

constexpr int32_t WINDOW_SIZE = 64;
constexpr uint32_t TEST_PIXEL = 0xff00ff00;
constexpr uint32_t MANY_TEXTURES = 1000;
constexpr uint64_t TEST_ARENA_SIZE = 8192;
constexpr uint64_t TEST_ALIGNMENT = 256;
constexpr float FONT_SCALE = 2.0f;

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

    renderer_wait_for_frame(&renderer);
    test_texture_lifetime(&run, &renderer);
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
