#include "core/file.hpp"
#include "core/log.hpp"
#include "platform/platform.hpp"
#include "renderer/renderer.hpp"
#include "ui/font.hpp"

#include <stdint.h>
#include <stdio.h>

#include <algorithm>
#include <array>

// Draws a series of heavy scenes with vsync off and prints frame times for each.
// Usage: benchmark

constexpr const char* WINDOW_TITLE = "pizzabox benchmark";
constexpr int32_t WINDOW_WIDTH = 1280;
constexpr int32_t WINDOW_HEIGHT = 720;

// Laptop GPUs can stall for half a second while they ramp up to a heavier load, so each case
// warms up for a while before it is measured.
constexpr double WARMUP_SECONDS = 1.0;
constexpr uint32_t MAX_MEASURED_FRAMES = 600;
constexpr uint32_t MIN_MEASURED_FRAMES = 10;
constexpr double MEASURE_SECONDS = 3.0;
constexpr double PERCENTILE_99 = 0.99;
constexpr double MILLISECONDS_PER_SECOND = 1000.0;

constexpr uint32_t TEXTURE_COUNT = 3;
constexpr int32_t TEXTURE_SIZE = 16;
constexpr uint32_t RGBA_BYTES_PER_PIXEL = 4;
constexpr uint8_t CHANNEL_MAX = 255;
constexpr uint8_t CHANNEL_DARK = 96;
constexpr int32_t CHECKER_CELL = 4;
constexpr float ROTATION_STEP = 0.01f;
constexpr float SPRITE_SIZE = 16.0f;
constexpr float TEXT_SCALE = 2.0f;
constexpr uint32_t TEXT_LINE_HEIGHT = 16;
constexpr uint32_t TEXT_RANGE_X = 640;
constexpr RendererColor TEXT_COLOR = { 1.0f, 0.92f, 0.32f };
constexpr uint32_t RECT_SHADE_COUNT = 7;
constexpr const char* TEXT_LINE = "HELLO WORLD HELLO WORLD HELLO WORLD HELLO WORLD ";
constexpr uint32_t TEXT_LINE_LENGTH = 48;

// Large primes spread the sprites over the screen without visible patterns.
constexpr uint32_t SCATTER_PRIME_X = 7919;
constexpr uint32_t SCATTER_PRIME_Y = 104729;

constexpr RendererColor CLEAR_COLOR = { 0.05f, 0.06f, 0.08f };

enum class BenchmarkScene
{
    RECTS,
    SPRITES_ONE_TEXTURE,
    SPRITES_MIXED_TEXTURES,
    SPRITES_SHADER_SWITCHES,
    SPRITES_ROTATED,
    SPRITES_SMOOTH,
    TEXT,
};

struct BenchmarkCase
{
    const char* name;
    BenchmarkScene scene;
    uint32_t count;
    uint32_t sprites_per_shader = 0;
};

// A cheap custom shader for the shader-switching cases: the default with red and blue swapped.
// Its source is tools/test-shaders/swizzle.hlsl; build.bat compiles it here.
constexpr const char* SWAP_SHADER_PATH = "obj/test-shaders/swizzle.cso";
constexpr uint32_t SHADER_FILE_MAX = 16384;
constexpr BenchmarkCase BENCHMARK_CASES[] = {
    { "rects 1k", BenchmarkScene::RECTS, 1000 },
    { "rects 10k", BenchmarkScene::RECTS, 10000 },
    { "rects 100k", BenchmarkScene::RECTS, 100000 },
    { "sprites 1k, 1 texture", BenchmarkScene::SPRITES_ONE_TEXTURE, 1000 },
    { "sprites 10k, 1 texture", BenchmarkScene::SPRITES_ONE_TEXTURE, 10000 },
    { "sprites 100k, 1 texture", BenchmarkScene::SPRITES_ONE_TEXTURE, 100000 },
    { "sprites 10k, 3 textures mixed", BenchmarkScene::SPRITES_MIXED_TEXTURES, 10000 },
    { "sprites 10k, rotated+flipped", BenchmarkScene::SPRITES_ROTATED, 10000 },
    { "sprites 100k, SMOOTH rotated", BenchmarkScene::SPRITES_SMOOTH, 100000 },
    { "sprites 100k, rotated+flipped", BenchmarkScene::SPRITES_ROTATED, 100000 },
    { "sprites 10k, shader every 100", BenchmarkScene::SPRITES_SHADER_SWITCHES, 10000, 100 },
    { "sprites 10k, shader every 10", BenchmarkScene::SPRITES_SHADER_SWITCHES, 10000, 10 },
    { "text 2k chars", BenchmarkScene::TEXT, 2000 },
    { "text 20k chars", BenchmarkScene::TEXT, 20000 },
};

struct BenchmarkResult
{
    uint32_t frames;
    RendererFrameStats renderer_stats;
    double average_milliseconds;
    double percentile_99_milliseconds;
    double record_milliseconds;
    double max_milliseconds;
    double gpu_milliseconds;
};

// What the scenes draw with.
struct BenchmarkAssets
{
    Font font;
    RendererTextureHandle textures[TEXTURE_COUNT];
    RendererTextureHandle smooth_texture;
    RendererShaderHandle swap_shader;
};

static bool benchmark_create_textures(RendererState* renderer,
                                      RendererTextureHandle* textures,
                                      RendererTextureHandle* smooth_texture);
static void benchmark_draw_scene(RendererState* renderer,
                                 const BenchmarkAssets& assets,
                                 const BenchmarkCase& benchmark_case,
                                 uint32_t frame);
static bool benchmark_run_case(PlatformState* platform,
                               RendererState* renderer,
                               const BenchmarkAssets& assets,
                               const BenchmarkCase& benchmark_case,
                               BenchmarkResult* result);
static RendererRect benchmark_scatter_rect(uint32_t index, uint32_t frame, float size);
static RendererShaderHandle benchmark_load_shader(RendererState* renderer, const char* path);

int main()
{
    PlatformState platform = {};
    PlatformDescription platform_description = {};
    platform_description.title = WINDOW_TITLE;
    platform_description.width = WINDOW_WIDTH;
    platform_description.height = WINDOW_HEIGHT;

    if (!platform_init(&platform, platform_description))
    {
        log_error("Platform initialization failed");
        return 1;
    }

    RendererState renderer = {};
    RendererDescription renderer_description = {};
    renderer_description.native_window = platform.window_handle;
    renderer_description.width = platform.width;
    renderer_description.height = platform.height;
    renderer_description.vsync = false;

    if (!renderer_init(&renderer, renderer_description))
    {
        log_error("Renderer initialization failed");
        platform_shutdown(&platform);
        return 1;
    }

    BenchmarkAssets assets = {};
    if (!benchmark_create_textures(&renderer, assets.textures, &assets.smooth_texture))
    {
        renderer_shutdown(&renderer);
        platform_shutdown(&platform);
        return 1;
    }

    platform_show_window(&platform);

    assets.swap_shader = benchmark_load_shader(&renderer, SWAP_SHADER_PATH);
    if (!font_init(&assets.font, &renderer) || assets.swap_shader.value == 0)
    {
        renderer_shutdown(&renderer);
        platform_shutdown(&platform);
        return 1;
    }

    int exit_code = 0;
    for (const BenchmarkCase& benchmark_case : BENCHMARK_CASES)
    {
        BenchmarkResult result = {};
        if (!benchmark_run_case(&platform, &renderer, assets, benchmark_case, &result))
        {
            log_error("Benchmark stopped: the window was closed");
            exit_code = 1;
            break;
        }

        double frames_per_second = MILLISECONDS_PER_SECOND / result.average_milliseconds;
        log_output("%-30s avg %6.3f  p99 %6.3f  max %7.3f  cpu %6.3f  gpu %6.3f ms  "
                   "%7.1f fps  %6u quads %3u draws",
                   benchmark_case.name,
                   result.average_milliseconds,
                   result.percentile_99_milliseconds,
                   result.max_milliseconds,
                   result.record_milliseconds,
                   result.gpu_milliseconds,
                   frames_per_second,
                   result.renderer_stats.quads,
                   result.renderer_stats.draw_calls);
    }

    renderer_shutdown(&renderer);
    platform_shutdown(&platform);
    return exit_code;
}

static bool benchmark_create_textures(RendererState* renderer,
                                      RendererTextureHandle* textures,
                                      RendererTextureHandle* smooth_texture)
{
    constexpr RendererColor TEXTURE_TINTS[TEXTURE_COUNT] = {
        { 1.0f, 0.3f, 0.3f },
        { 0.3f, 1.0f, 0.3f },
        { 0.3f, 0.3f, 1.0f },
    };

    std::array<uint8_t, TEXTURE_SIZE * TEXTURE_SIZE * RGBA_BYTES_PER_PIXEL> pixels = {};

    for (uint32_t texture_index = 0; texture_index < TEXTURE_COUNT; ++texture_index)
    {
        RendererColor tint = TEXTURE_TINTS[texture_index];

        for (int32_t y = 0; y < TEXTURE_SIZE; ++y)
        {
            for (int32_t x = 0; x < TEXTURE_SIZE; ++x)
            {
                // A checkerboard, so sampling mistakes are visible.
                bool light = ((x / CHECKER_CELL) + (y / CHECKER_CELL)) % 2 == 0;
                uint8_t level = light ? CHANNEL_MAX : CHANNEL_DARK;
                uint8_t* pixel = &pixels[(y * TEXTURE_SIZE + x) * RGBA_BYTES_PER_PIXEL];
                pixel[0] = (uint8_t)(level * tint.red);
                pixel[1] = (uint8_t)(level * tint.green);
                pixel[2] = (uint8_t)(level * tint.blue);
                pixel[3] = CHANNEL_MAX;
            }
        }

        RendererTextureDescription description = {};
        description.width = TEXTURE_SIZE;
        description.height = TEXTURE_SIZE;
        description.rgba_pixels = pixels.data();

        textures[texture_index] = renderer_create_texture(renderer, description);
        if (textures[texture_index].value == 0)
        {
            log_error("Benchmark texture %u could not be created", texture_index);
            return false;
        }

        // The last checkerboard again, smooth, for the SMOOTH case.
        if (texture_index == TEXTURE_COUNT - 1)
        {
            description.filter = RendererTextureFilter::SMOOTH;
            *smooth_texture = renderer_create_texture(renderer, description);
            if (smooth_texture->value == 0)
            {
                log_error("The smooth benchmark texture could not be created");
                return false;
            }
        }
    }

    return true;
}

static void benchmark_draw_scene(RendererState* renderer,
                                 const BenchmarkAssets& assets,
                                 const BenchmarkCase& benchmark_case,
                                 uint32_t frame)
{
    switch (benchmark_case.scene)
    {
        case BenchmarkScene::RECTS:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                RendererRect rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                float shade = (float)(index % RECT_SHADE_COUNT) / (float)RECT_SHADE_COUNT;
                RendererColor color = { shade, 0.6f, 0.9f };
                renderer_draw_rect(renderer, rect, color);
            }
            break;

        case BenchmarkScene::SPRITES_ONE_TEXTURE:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                RendererRect rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                renderer_draw_texture(renderer, assets.textures[0], rect);
            }
            break;

        case BenchmarkScene::SPRITES_MIXED_TEXTURES:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                RendererRect rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                renderer_draw_texture(renderer, assets.textures[index % TEXTURE_COUNT], rect);
            }
            break;

        case BenchmarkScene::SPRITES_SHADER_SWITCHES:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                // Alternate between the default and the custom shader every few sprites.
                bool custom = (index / benchmark_case.sprites_per_shader) % 2 == 1;
                RendererShaderHandle shader = custom ? assets.swap_shader : RendererShaderHandle{};
                renderer_set_shader(renderer, shader);

                RendererRect rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                renderer_draw_texture(renderer, assets.textures[0], rect);
            }
            break;

        case BenchmarkScene::SPRITES_ROTATED:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                RendererSprite sprite = {};
                sprite.texture = assets.textures[0];
                sprite.rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                sprite.rotation = (float)(index + frame) * ROTATION_STEP;
                sprite.flip_x = (index % 2) == 1;
                renderer_draw_sprite(renderer, sprite);
            }
            break;

        case BenchmarkScene::SPRITES_SMOOTH:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                RendererSprite sprite = {};
                sprite.texture = assets.smooth_texture;
                sprite.rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                sprite.rotation = (float)(index + frame) * ROTATION_STEP;
                renderer_draw_sprite(renderer, sprite);
            }
            break;

        case BenchmarkScene::TEXT:
        {
            uint32_t line_count = benchmark_case.count / TEXT_LINE_LENGTH;
            for (uint32_t line = 0; line < line_count; ++line)
            {
                uint32_t line_top = line * TEXT_LINE_HEIGHT;
                float x = (float)((line * SCATTER_PRIME_X + frame) % TEXT_RANGE_X);
                float y = (float)(line_top % (uint32_t)WINDOW_HEIGHT);
                font_draw_text(renderer, assets.font, TEXT_LINE, x, y, TEXT_SCALE, TEXT_COLOR);
            }
            break;
        }
    }
}

static bool benchmark_run_case(PlatformState* platform,
                               RendererState* renderer,
                               const BenchmarkAssets& assets,
                               const BenchmarkCase& benchmark_case,
                               BenchmarkResult* result)
{
    std::array<double, MAX_MEASURED_FRAMES> frame_milliseconds = {};
    uint32_t measured_frames = 0;
    double record_total = 0.0;
    double gpu_total = 0.0;
    uint32_t gpu_samples = 0;
    double warmup_end = platform_get_seconds(*platform) + WARMUP_SECONDS;
    double measure_start = 0.0;

    for (uint32_t frame = 0; measured_frames < MAX_MEASURED_FRAMES; ++frame)
    {
        double frame_start = platform_get_seconds(*platform);

        renderer_wait_for_frame(renderer);
        platform_poll_events(platform);
        if (platform_should_quit(*platform))
        {
            return false;
        }

        double record_start = platform_get_seconds(*platform);
        renderer_begin_frame(renderer, CLEAR_COLOR);
        benchmark_draw_scene(renderer, assets, benchmark_case, frame);
        double recorded = platform_get_seconds(*platform);
        renderer_end_frame(renderer);

        double frame_end = platform_get_seconds(*platform);

        if (frame_end < warmup_end)
        {
            measure_start = frame_end;
            continue;
        }

        frame_milliseconds[measured_frames] = (frame_end - frame_start) * MILLISECONDS_PER_SECOND;
        double record_milliseconds = (recorded - record_start) * MILLISECONDS_PER_SECOND;
        record_total += record_milliseconds;

        RendererGpuTime gpu_time = renderer_get_gpu_time(*renderer);
        if (gpu_time.available)
        {
            gpu_total += gpu_time.milliseconds;
            gpu_samples += 1;
        }

        measured_frames += 1;

        bool enough_time = frame_end - measure_start >= MEASURE_SECONDS;
        if (enough_time && measured_frames >= MIN_MEASURED_FRAMES)
        {
            break;
        }
    }

    double total = 0.0;
    for (uint32_t index = 0; index < measured_frames; ++index)
    {
        total += frame_milliseconds[index];
    }

    result->max_milliseconds = 0.0;
    for (uint32_t index = 0; index < measured_frames; ++index)
    {
        if (frame_milliseconds[index] > result->max_milliseconds)
        {
            result->max_milliseconds = frame_milliseconds[index];
        }
    }

    std::sort(frame_milliseconds.begin(), frame_milliseconds.begin() + measured_frames);
    uint32_t percentile_index = (uint32_t)((double)(measured_frames - 1) * PERCENTILE_99);

    result->frames = measured_frames;
    result->renderer_stats = renderer_get_frame_stats(*renderer);
    result->average_milliseconds = total / (double)measured_frames;
    result->record_milliseconds = record_total / (double)measured_frames;
    result->gpu_milliseconds = gpu_samples > 0 ? gpu_total / (double)gpu_samples : 0.0;
    result->percentile_99_milliseconds = frame_milliseconds[percentile_index];
    return true;
}

static RendererRect benchmark_scatter_rect(uint32_t index, uint32_t frame, float size)
{
    uint32_t range_x = (uint32_t)WINDOW_WIDTH - (uint32_t)size;
    uint32_t range_y = (uint32_t)WINDOW_HEIGHT - (uint32_t)size;

    RendererRect rect = {};
    rect.x = (float)((index * SCATTER_PRIME_X + frame) % range_x);
    rect.y = (float)((index * SCATTER_PRIME_Y + frame / 2) % range_y);
    rect.width = size;
    rect.height = size;
    return rect;
}

// Loads compiled shader bytecode and creates the shader. Returns handle 0 on failure.
static RendererShaderHandle benchmark_load_shader(RendererState* renderer, const char* path)
{
    std::array<uint8_t, SHADER_FILE_MAX> bytecode = {};

    FILE* file = file_open(path, "rb");
    if (!file)
    {
        log_error("Benchmark shader '%s' is missing; build.bat compiles it", path);
        return {};
    }

    size_t size = fread(bytecode.data(), 1, bytecode.size(), file);
    if (fclose(file) != 0)
    {
        return {};
    }

    return renderer_create_shader(renderer, path, bytecode.data(), size);
}
