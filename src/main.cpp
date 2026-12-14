#include "audio/audio.hpp"
#include "core/game.hpp"
#include "core/log.hpp"
#include "platform/platform.hpp"
#include "renderer/renderer.hpp"
#include "resources/resource_manager.hpp"
#include "ui/font.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

constexpr const char* WINDOW_TITLE = "pizzabox";
constexpr int32_t WINDOW_WIDTH = 1280;
constexpr int32_t WINDOW_HEIGHT = 720;

constexpr uint64_t MEGABYTE = 1024ull * 1024ull;
constexpr uint64_t PERMANENT_ARENA_SIZE = 64 * MEGABYTE;
constexpr uint64_t FRAME_ARENA_SIZE = 8 * MEGABYTE;
constexpr uint64_t LEVEL_ARENA_SIZE = 64 * MEGABYTE;

constexpr const char* RESOURCE_PACK_PATH = "data.pak";
constexpr RendererColor CLEAR_COLOR = { 0.05f, 0.06f, 0.08f };

// The demo draws the last block with this shader.
constexpr const char* DEMO_SHADER_PATH = "resources/shaders/shimmer.hlsl";
constexpr uint32_t DEMO_SHADED_TEXTURE = 2;

constexpr const char* MUSIC_PATH = "resources/audio/music_loop.wav";
constexpr uint32_t SOUND_EFFECT_COUNT = 2;
constexpr const char* SOUND_EFFECT_PATHS[SOUND_EFFECT_COUNT] = {
    "resources/audio/sfx_a.wav",
    "resources/audio/sfx_b.wav",
};
constexpr float SOUND_EFFECT_INTERVAL_SECONDS = 1.5f;

// A long stall (a breakpoint, dragging the window) is clamped so the game doesn't try to catch
// up on seconds of fixed steps at once.
constexpr float MAX_FRAME_SECONDS = 0.25f;

// The stats line in the top-left corner, refreshed a few times a second so it stays readable.
constexpr float STATS_REFRESH_SECONDS = 0.25f;
constexpr uint32_t STATS_TEXT_LENGTH = 96;
constexpr float STATS_X = 8.0f;
constexpr float STATS_Y = 8.0f;
constexpr float STATS_SCALE = 2.0f;
constexpr RendererColor STATS_COLOR = { 0.8f, 0.85f, 0.9f };
constexpr double MILLISECONDS_PER_SECOND = 1000.0;

struct DemoTexture
{
    const char* path;
    RendererRect rect;
};

struct DemoText
{
    const char* text;
    float x;
    float y;
    float scale;
    RendererColor color;
};

constexpr uint32_t DEMO_TEXTURE_COUNT = 3;
constexpr DemoTexture DEMO_TEXTURES[DEMO_TEXTURE_COUNT] = {
    { "resources/textures/block_red.ppm", { 160.0f, 220.0f, 192.0f, 192.0f } },
    { "resources/textures/block_green.ppm", { 544.0f, 220.0f, 192.0f, 192.0f } },
    { "resources/textures/block_blue.ppm", { 928.0f, 220.0f, 192.0f, 192.0f } },
};

// The triangle's corners in pixels around its center, before rotation.
constexpr uint32_t TRIANGLE_CORNERS = 3;
constexpr RendererPoint DEMO_TRIANGLE_CENTER = { 640.0f, 360.0f };
constexpr RendererPoint DEMO_TRIANGLE_POINTS[TRIANGLE_CORNERS] = {
    { 0.0f, -200.0f },
    { 350.0f, 160.0f },
    { -350.0f, 160.0f },
};
constexpr RendererColor DEMO_TRIANGLE_COLORS[TRIANGLE_CORNERS] = {
    { 1.0f, 0.0f, 0.0f },
    { 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.35f, 1.0f },
};

constexpr DemoText DEMO_TEXTS[] = {
    { "HELLO WORLD", 112.0f, 72.0f, 8.0f, { 1.0f, 0.92f, 0.32f } },
    { "HELLO WORLD", 420.0f, 520.0f, 4.0f, { 0.38f, 0.86f, 1.0f } },
    { "HELLO WORLD", 760.0f, 600.0f, 3.0f, { 0.9f, 0.5f, 1.0f } },
};

struct DemoAudio
{
    bool ready;
    AudioSound music;
    AudioSound sound_effects[SOUND_EFFECT_COUNT];
    float seconds_until_effect;
    uint32_t next_effect;
};

struct DemoStats
{
    double seconds_until_refresh;
    uint32_t frames_since_refresh;
    double seconds_since_refresh;
    double worst_frame_seconds;
    char text[STATS_TEXT_LENGTH];
};

static void demo_load_textures(ResourceManager* resources, RendererTextureHandle* textures);
static bool demo_load_sound(ResourceManager* resources, const char* path, AudioSound* sound);
static bool demo_load_audio(ResourceManager* resources, DemoAudio* demo_audio);
static void demo_update_audio(AudioManager* audio, DemoAudio* demo_audio, float delta_seconds);
static void demo_update_stats(DemoStats* stats, const RendererState& renderer, double seconds);
static void demo_draw(RendererState* renderer,
                      const Font& font,
                      const GameState& game,
                      float step_blend,
                      const RendererTextureHandle* textures,
                      RendererShaderHandle shimmer,
                      const DemoStats& stats);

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
    renderer_description.vsync = true;

    if (!renderer_init(&renderer, renderer_description))
    {
        log_error("Renderer initialization failed");
        platform_shutdown(&platform);
        return 1;
    }

    GameState game = {};
    GameMemorySizes memory_sizes = {};
    memory_sizes.permanent_arena_size = PERMANENT_ARENA_SIZE;
    memory_sizes.frame_arena_size = FRAME_ARENA_SIZE;
    memory_sizes.level_arena_size = LEVEL_ARENA_SIZE;

    if (!game_init(&game, memory_sizes))
    {
        log_error("Game initialization failed");
        renderer_shutdown(&renderer);
        platform_shutdown(&platform);
        return 1;
    }

    ResourceManager resources = {};
    resource_manager_init(&resources,
                          &game.permanent_arena,
                          &renderer,
                          RESOURCE_PACK_PATH);

    Font font = {};
    if (!font_init(&font, &renderer))
    {
        log_warning("Text won't be drawn");
    }

    RendererTextureHandle textures[DEMO_TEXTURE_COUNT] = {};
    demo_load_textures(&resources, textures);

    // Without the shader the block is drawn plain.
    RendererShaderHandle shimmer = resource_manager_load_shader(&resources, DEMO_SHADER_PATH);

    AudioManager audio = {};
    DemoAudio demo_audio = {};
    if (audio_init(&audio))
    {
        demo_audio.ready = demo_load_audio(&resources, &demo_audio) &&
                           audio_play_sound(&audio, demo_audio.music, true);
    }

    log_info("Ready in %.1f ms", platform_get_seconds(platform) * MILLISECONDS_PER_SECOND);

    // Startup time isn't game time: without this the first frame would catch up on it.
    platform_get_delta_seconds(&platform);

    DemoStats stats = {};
    float step_accumulator = 0.0f;
    bool window_shown = false;
    bool vsync = true;
    bool vsync_key_was_down = false;

    while (true)
    {
        renderer_wait_for_frame(&renderer);
        platform_poll_events(&platform);
        if (platform_should_quit(platform) || platform_is_key_down(platform, PlatformKey::ESCAPE))
        {
            break;
        }

        bool vsync_key_down = platform_is_key_down(platform, PlatformKey::V);
        if (vsync_key_down && !vsync_key_was_down)
        {
            vsync = !vsync;
            renderer_set_vsync(&renderer, vsync);
            log_info("Vsync %s", vsync ? "on" : "off");
        }
        vsync_key_was_down = vsync_key_down;

        // A minimized window has nothing to draw: sleep until a message arrives.
        if (platform.width == 0 || platform.height == 0)
        {
            platform_wait_for_events(&platform);
            platform_get_delta_seconds(&platform);
            continue;
        }

        if (renderer_is_device_lost(renderer))
        {
            log_error("Stopping: the GPU device was lost");
            break;
        }

        if (!renderer_resize(&renderer, platform.width, platform.height))
        {
            log_error("Stopping: the renderer could not resize");
            break;
        }

        float delta_seconds = platform_get_delta_seconds(&platform);
        if (delta_seconds > MAX_FRAME_SECONDS)
        {
            delta_seconds = MAX_FRAME_SECONDS;
        }

        // Game logic runs in fixed steps; drawing blends between the last two steps.
        game_begin_frame(&game);
        step_accumulator += delta_seconds;
        while (step_accumulator >= GAME_STEP_SECONDS)
        {
            game_update(&game);
            step_accumulator -= GAME_STEP_SECONDS;
        }

        demo_update_audio(&audio, &demo_audio, delta_seconds);
        demo_update_stats(&stats, renderer, delta_seconds);

        float step_blend = step_accumulator / GAME_STEP_SECONDS;
        demo_draw(&renderer, font, game, step_blend, textures, shimmer, stats);

        // The window stays hidden until the first frame is ready, so it never shows up blank.
        if (!window_shown)
        {
            platform_show_window(&platform);
            window_shown = true;
        }
    }

    audio_shutdown(&audio);
    game_shutdown(&game);
    renderer_shutdown(&renderer);
    platform_shutdown(&platform);
    return 0;
}

static void demo_load_textures(ResourceManager* resources, RendererTextureHandle* textures)
{
    for (uint32_t index = 0; index < DEMO_TEXTURE_COUNT; ++index)
    {
        textures[index] = resource_manager_load_texture(resources, DEMO_TEXTURES[index].path);
        if (textures[index].value == 0)
        {
            log_warning("Demo texture '%s' is missing; it won't be drawn",
                        DEMO_TEXTURES[index].path);
        }
    }
}

static bool demo_load_sound(ResourceManager* resources, const char* path, AudioSound* sound)
{
    const uint8_t* data = nullptr;
    uint64_t data_size = 0;

    if (!resource_manager_load_audio(resources, path, &data, &data_size))
    {
        return false;
    }

    if (!audio_load_wav(sound, data, data_size))
    {
        log_error("Sound '%s' could not be loaded", path);
        return false;
    }

    return true;
}

static bool demo_load_audio(ResourceManager* resources, DemoAudio* demo_audio)
{
    if (!demo_load_sound(resources, MUSIC_PATH, &demo_audio->music))
    {
        return false;
    }

    for (uint32_t index = 0; index < SOUND_EFFECT_COUNT; ++index)
    {
        AudioSound* effect = &demo_audio->sound_effects[index];
        if (!demo_load_sound(resources, SOUND_EFFECT_PATHS[index], effect))
        {
            return false;
        }
    }

    demo_audio->seconds_until_effect = SOUND_EFFECT_INTERVAL_SECONDS;
    return true;
}

static void demo_update_audio(AudioManager* audio, DemoAudio* demo_audio, float delta_seconds)
{
    if (!demo_audio->ready)
    {
        return;
    }

    demo_audio->seconds_until_effect -= delta_seconds;
    if (demo_audio->seconds_until_effect > 0.0f)
    {
        return;
    }

    demo_audio->seconds_until_effect = SOUND_EFFECT_INTERVAL_SECONDS;

    const AudioSound& effect = demo_audio->sound_effects[demo_audio->next_effect];
    demo_audio->next_effect = (demo_audio->next_effect + 1) % SOUND_EFFECT_COUNT;
    if (!audio_play_sound(audio, effect, false))
    {
        log_warning("Stopping demo sound effects after a playback failure");
        demo_audio->ready = false;
    }
}

static void demo_update_stats(DemoStats* stats, const RendererState& renderer, double seconds)
{
    stats->frames_since_refresh += 1;
    stats->seconds_since_refresh += seconds;
    stats->seconds_until_refresh -= seconds;
    if (seconds > stats->worst_frame_seconds)
    {
        stats->worst_frame_seconds = seconds;
    }

    if (stats->seconds_until_refresh > 0.0)
    {
        return;
    }

    double average_seconds = stats->seconds_since_refresh / (double)stats->frames_since_refresh;
    RendererFrameStats frame = renderer_get_frame_stats(renderer);
    RendererGpuTime gpu = renderer_get_gpu_time(renderer);
    snprintf(stats->text, sizeof(stats->text),
             "%.0f FPS  %.2f MS  WORST %.2f  GPU %.2f  %u QUADS  %u DRAWS",
             1.0 / average_seconds,
             average_seconds * MILLISECONDS_PER_SECOND,
             stats->worst_frame_seconds * MILLISECONDS_PER_SECOND,
             gpu.available ? gpu.milliseconds : 0.0,
             frame.quads,
             frame.draw_calls);

    stats->frames_since_refresh = 0;
    stats->seconds_since_refresh = 0.0;
    stats->worst_frame_seconds = 0.0;
    stats->seconds_until_refresh = STATS_REFRESH_SECONDS;
}

static void demo_draw(RendererState* renderer,
                      const Font& font,
                      const GameState& game,
                      float step_blend,
                      const RendererTextureHandle* textures,
                      RendererShaderHandle shimmer,
                      const DemoStats& stats)
{
    renderer_begin_frame(renderer, CLEAR_COLOR);

    float previous = game.previous_triangle_angle_radians;
    float angle = previous + (game.triangle_angle_radians - previous) * step_blend;
    float cosine = cosf(angle);
    float sine = sinf(angle);

    RendererPoint points[TRIANGLE_CORNERS] = {};
    for (uint32_t index = 0; index < TRIANGLE_CORNERS; ++index)
    {
        RendererPoint corner = DEMO_TRIANGLE_POINTS[index];
        points[index].x = DEMO_TRIANGLE_CENTER.x + corner.x * cosine - corner.y * sine;
        points[index].y = DEMO_TRIANGLE_CENTER.y + corner.x * sine + corner.y * cosine;
    }

    renderer_draw_triangle(renderer, points, DEMO_TRIANGLE_COLORS);

    for (uint32_t index = 0; index < DEMO_TEXTURE_COUNT; ++index)
    {
        if (index == DEMO_SHADED_TEXTURE)
        {
            RendererShaderParameters parameters = {};
            parameters.values[0] = game.elapsed_seconds;
            renderer_set_shader(renderer, shimmer);
            renderer_set_shader_parameters(renderer, parameters);
        }

        renderer_draw_texture(renderer, textures[index], DEMO_TEXTURES[index].rect);
        renderer_set_shader(renderer, RendererShaderHandle{});
    }

    for (const DemoText& text : DEMO_TEXTS)
    {
        font_draw_text(renderer, font, text.text, text.x, text.y, text.scale, text.color);
    }

    font_draw_text(renderer, font, stats.text, STATS_X, STATS_Y, STATS_SCALE, STATS_COLOR);

    renderer_end_frame(renderer);
}
