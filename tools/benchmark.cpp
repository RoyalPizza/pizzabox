#include "core/file.hpp"
#include "core/log.hpp"
#include "platform/platform.hpp"
#include "renderer/camera.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shapes.hpp"
#include "ui/font.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
    MESH,
    CIRCLES,
    LINES,
    TARGET_SWITCHES,
    SHADER_TEXTURE_SWITCHES,
    GAME_FRAME,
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
    { "mesh 100k triangles, moving", BenchmarkScene::MESH, 100000 },
    { "circles 10k (120k triangles)", BenchmarkScene::CIRCLES, 10000 },
    { "lines 50k", BenchmarkScene::LINES, 50000 },
    { "render target switch x100", BenchmarkScene::TARGET_SWITCHES, 100 },
    { "shader textures every 100", BenchmarkScene::SHADER_TEXTURE_SWITCHES, 10000, 100 },
    { "game frame (tiles+sprites+ui)", BenchmarkScene::GAME_FRAME, 1000 },
};

// The mesh case: a grid of MESH_GRID x MESH_GRID cells (two triangles each) drawn as often as it
// takes, every vertex moved each frame the way animation would.
constexpr uint32_t MESH_GRID = 100;
constexpr uint32_t MESH_VERTICES = (MESH_GRID + 1) * (MESH_GRID + 1);
constexpr uint32_t MESH_INDICES = MESH_GRID * MESH_GRID * 6;
constexpr float MESH_CELL = 6.0f;
constexpr float MESH_WAVE = 3.0f;
constexpr float MESH_ROW_SQUASH = 0.7f;
constexpr float CIRCLE_RADIUS = 6.0f;
constexpr float LINE_LENGTH = 24.0f;
constexpr float LINE_THICKNESS = 1.0f;
constexpr int32_t TARGET_SIZE = 128;
constexpr uint32_t TARGET_SPRITES = 50;

// The game frame: a 16x16 tilemap filling the screen through a scrolling camera, moving sprites
// (some turning), a few lines of text, debug outlines and circles, and a minimap render target.
constexpr uint32_t TILE_SIZE = 16;
constexpr uint32_t TILES_ACROSS = 82;
constexpr uint32_t TILES_DOWN = 47;
constexpr uint32_t GAME_TEXT_LINES = 6;
constexpr uint32_t GAME_OUTLINES = 50;
constexpr uint32_t GAME_CIRCLES = 20;
constexpr float GAME_MINIMAP_ZOOM = 0.1f;
constexpr int32_t GAME_MINIMAP_WIDTH = 132;
constexpr int32_t GAME_MINIMAP_HEIGHT = 76;

static RendererVertex mesh_vertices[MESH_VERTICES];
static uint16_t mesh_indices[MESH_INDICES];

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
    RendererTextureHandle target;
    RendererTextureHandle minimap;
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
static void benchmark_build_mesh_indices();
static void benchmark_draw_mesh(RendererState* renderer, const BenchmarkAssets& assets,
                                uint32_t triangles, uint32_t frame);
static void benchmark_draw_game_world(RendererState* renderer, const BenchmarkAssets& assets,
                                      uint32_t sprites, uint32_t frame);
static void benchmark_draw_game_frame(RendererState* renderer, const BenchmarkAssets& assets,
                                      uint32_t sprites, uint32_t frame);

// Usage: benchmark [msaa <samples>] [gamma]
int main(int argc, char** argv)
{
    uint32_t multisample_count = 1;
    bool gamma_correct = false;
    for (int index = 1; index < argc; ++index)
    {
        if (strcmp(argv[index], "gamma") == 0)
        {
            gamma_correct = true;
        }
        else if (strcmp(argv[index], "msaa") == 0 && index + 1 < argc)
        {
            multisample_count = (uint32_t)atoi(argv[index + 1]);
            index += 1;
        }
        else
        {
            log_error("usage: benchmark [msaa <samples>] [gamma]");
            return 1;
        }
    }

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
    renderer_description.multisample_count = multisample_count;
    renderer_description.gamma_correct = gamma_correct;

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
    assets.target = renderer_create_render_target(&renderer, TARGET_SIZE, TARGET_SIZE);
    assets.minimap = renderer_create_render_target(&renderer, GAME_MINIMAP_WIDTH,
                                                   GAME_MINIMAP_HEIGHT);
    benchmark_build_mesh_indices();
    log_output("config: anti-aliasing %ux, gamma correction %s", multisample_count,
               gamma_correct ? "on" : "off");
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
        description.pixels = pixels.data();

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

        case BenchmarkScene::MESH:
            benchmark_draw_mesh(renderer, assets, benchmark_case.count, frame);
            break;

        case BenchmarkScene::CIRCLES:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                RendererRect spot = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                RendererPoint center = { spot.x + CIRCLE_RADIUS, spot.y + CIRCLE_RADIUS };
                shapes_draw_circle(renderer, center, CIRCLE_RADIUS, TEXT_COLOR);
            }
            break;

        case BenchmarkScene::LINES:
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                RendererRect spot = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                float angle = (float)(index + frame) * ROTATION_STEP;
                RendererPoint from = { spot.x, spot.y };
                RendererPoint to = { spot.x + cosf(angle) * LINE_LENGTH,
                                     spot.y + sinf(angle) * LINE_LENGTH };
                shapes_draw_line(renderer, from, to, LINE_THICKNESS, TEXT_COLOR);
            }
            break;

        case BenchmarkScene::TARGET_SWITCHES:
            // Into the target and back, count times: a few sprites each way.
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                renderer_set_render_target(renderer, assets.target);
                for (uint32_t sprite = 0; sprite < TARGET_SPRITES; ++sprite)
                {
                    RendererRect rect = benchmark_scatter_rect(sprite, frame + index, SPRITE_SIZE);
                    rect.x = fmodf(rect.x, (float)(TARGET_SIZE - (int32_t)SPRITE_SIZE));
                    rect.y = fmodf(rect.y, (float)(TARGET_SIZE - (int32_t)SPRITE_SIZE));
                    renderer_draw_texture(renderer, assets.textures[0], rect);
                }

                renderer_set_render_target(renderer, RendererTextureHandle{});
                RendererRect shown = benchmark_scatter_rect(index, frame, (float)TARGET_SIZE / 4);
                renderer_draw_texture(renderer, assets.target, shown);
            }
            break;

        case BenchmarkScene::SHADER_TEXTURE_SWITCHES:
            renderer_set_shader(renderer, assets.swap_shader);
            for (uint32_t index = 0; index < benchmark_case.count; ++index)
            {
                uint32_t group = index / benchmark_case.sprites_per_shader;
                renderer_set_shader_textures(renderer, &assets.textures[1 + group % 2], 1);
                RendererRect rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
                renderer_draw_texture(renderer, assets.textures[0], rect);
            }
            renderer_set_shader(renderer, RendererShaderHandle{});
            renderer_set_shader_textures(renderer, nullptr, 0);
            break;

        case BenchmarkScene::GAME_FRAME:
            benchmark_draw_game_frame(renderer, assets, benchmark_case.count, frame);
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

// Two triangles per grid cell; built once.
static void benchmark_build_mesh_indices()
{
    uint32_t stride = MESH_GRID + 1;
    uint32_t index = 0;
    for (uint32_t row = 0; row < MESH_GRID; ++row)
    {
        for (uint32_t column = 0; column < MESH_GRID; ++column)
        {
            uint16_t top_left = (uint16_t)(row * stride + column);
            uint16_t bottom_left = (uint16_t)(top_left + stride);
            mesh_indices[index++] = top_left;
            mesh_indices[index++] = (uint16_t)(top_left + 1);
            mesh_indices[index++] = (uint16_t)(bottom_left + 1);
            mesh_indices[index++] = top_left;
            mesh_indices[index++] = (uint16_t)(bottom_left + 1);
            mesh_indices[index++] = bottom_left;
        }
    }
}

// Moves every vertex of the grid each frame (like an animated mesh) and draws the grid until
// triangles are drawn, each copy shifted across the screen.
static void benchmark_draw_mesh(RendererState* renderer, const BenchmarkAssets& assets,
                                uint32_t triangles, uint32_t frame)
{
    uint32_t stride = MESH_GRID + 1;
    uint32_t per_grid = MESH_GRID * MESH_GRID * 2;
    for (uint32_t copy = 0; copy * per_grid < triangles; ++copy)
    {
        float offset_x = (float)((copy * SCATTER_PRIME_X) % (WINDOW_WIDTH / 2));
        for (uint32_t row = 0; row <= MESH_GRID; ++row)
        {
            for (uint32_t column = 0; column <= MESH_GRID; ++column)
            {
                float wave = sinf((float)(column + frame) * ROTATION_STEP * MESH_WAVE);
                RendererVertex& vertex = mesh_vertices[row * stride + column];
                vertex.x = offset_x + (float)column * MESH_CELL;
                vertex.y = (float)row * MESH_CELL * MESH_ROW_SQUASH + wave * MESH_WAVE;
                vertex.u = (float)column / (float)MESH_GRID;
                vertex.v = (float)row / (float)MESH_GRID;
            }
        }

        renderer_draw_mesh(renderer, assets.textures[copy % TEXTURE_COUNT], mesh_vertices,
                           MESH_VERTICES, mesh_indices, MESH_INDICES);
    }
}

// Tiles and sprites in world pixels: drawn for the main view and again into the minimap.
static void benchmark_draw_game_world(RendererState* renderer, const BenchmarkAssets& assets,
                                      uint32_t sprites, uint32_t frame)
{
    float tile = (float)TILE_SIZE;
    for (uint32_t row = 0; row < TILES_DOWN; ++row)
    {
        for (uint32_t column = 0; column < TILES_ACROSS; ++column)
        {
            RendererRect rect = { (float)column * tile, (float)row * tile, tile, tile };
            renderer_draw_texture(renderer, assets.textures[(row + column) % TEXTURE_COUNT], rect);
        }
    }

    for (uint32_t index = 0; index < sprites; ++index)
    {
        RendererSprite sprite = {};
        sprite.texture = assets.textures[index % TEXTURE_COUNT];
        sprite.rect = benchmark_scatter_rect(index, frame, SPRITE_SIZE);
        sprite.rect.x *= 2.0f;
        sprite.rect.y *= 2.0f;
        sprite.flip_x = (index % 2) == 1;
        if (index % 4 == 0)
        {
            sprite.rotation = (float)(index + frame) * ROTATION_STEP;
        }
        renderer_draw_sprite(renderer, sprite);
    }
}

// A frame like a real game's: world through a scrolling camera, a minimap, debug shapes, text.
static void benchmark_draw_game_frame(RendererState* renderer, const BenchmarkAssets& assets,
                                      uint32_t sprites, uint32_t frame)
{
    float world_width = (float)(TILES_ACROSS * TILE_SIZE);
    float world_height = (float)(TILES_DOWN * TILE_SIZE);
    RendererCamera camera = { (float)WINDOW_WIDTH / 2 + (float)(frame % 200),
                              (float)WINDOW_HEIGHT / 2, 1.0f };
    RendererCamera minimap_camera = { world_width / 2, world_height / 2, GAME_MINIMAP_ZOOM };

    renderer_set_render_target(renderer, assets.minimap);
    renderer_clear(renderer, CLEAR_COLOR);
    renderer_set_camera(renderer, minimap_camera);
    benchmark_draw_game_world(renderer, assets, sprites, frame);
    renderer_set_render_target(renderer, RendererTextureHandle{});

    renderer_set_camera(renderer, camera);
    benchmark_draw_game_world(renderer, assets, sprites, frame);

    for (uint32_t index = 0; index < GAME_OUTLINES; ++index)
    {
        RendererRect box = benchmark_scatter_rect(index, frame, SPRITE_SIZE * 2);
        shapes_draw_rect_outline(renderer, box, LINE_THICKNESS, TEXT_COLOR);
    }

    for (uint32_t index = 0; index < GAME_CIRCLES; ++index)
    {
        RendererRect spot = benchmark_scatter_rect(index, frame, SPRITE_SIZE * 4);
        RendererPoint center = { spot.x, spot.y };
        shapes_draw_circle_outline(renderer, center, SPRITE_SIZE * 2, LINE_THICKNESS, TEXT_COLOR);
    }

    renderer_set_screen_space(renderer);
    RendererRect minimap_rect = { (float)(WINDOW_WIDTH - GAME_MINIMAP_WIDTH - 8), 8,
                                  (float)GAME_MINIMAP_WIDTH, (float)GAME_MINIMAP_HEIGHT };
    renderer_draw_texture(renderer, assets.minimap, minimap_rect);
    for (uint32_t line = 0; line < GAME_TEXT_LINES; ++line)
    {
        font_draw_text(renderer, assets.font, TEXT_LINE, 8, 8 + (float)(line * TEXT_LINE_HEIGHT),
                       TEXT_SCALE, TEXT_COLOR);
    }
}
