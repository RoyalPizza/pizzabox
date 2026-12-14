#include "audio/audio.hpp"
#include "core/game.hpp"
#include "core/log.hpp"
#include "platform/platform.hpp"
#include "renderer/renderer.hpp"
#include "resources/resource_manager.hpp"
#include "ui/font.hpp"

#include <stdint.h>

constexpr const char* WINDOW_TITLE = "pizzabox";
constexpr int32_t WINDOW_WIDTH = 1280;
constexpr int32_t WINDOW_HEIGHT = 720;

constexpr uint64_t MEGABYTE = 1024ull * 1024ull;
constexpr uint64_t PERMANENT_ARENA_SIZE = 64 * MEGABYTE;
constexpr uint64_t FRAME_ARENA_SIZE = 8 * MEGABYTE;
constexpr uint64_t LEVEL_ARENA_SIZE = 64 * MEGABYTE;

constexpr const char* RESOURCE_PACK_PATH = "data.pak";
constexpr RendererColor CLEAR_COLOR = { 0.05f, 0.06f, 0.08f };

constexpr const char* MUSIC_PATH = "resources/audio/music_loop.wav";
constexpr uint32_t SOUND_EFFECT_COUNT = 2;
constexpr const char* SOUND_EFFECT_PATHS[SOUND_EFFECT_COUNT] = {
    "resources/audio/sfx_a.wav",
    "resources/audio/sfx_b.wav",
};
constexpr float SOUND_EFFECT_INTERVAL_SECONDS = 1.5f;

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

static void demo_load_textures(ResourceManager* resources, RendererTextureHandle* textures);
static bool demo_load_sound(ResourceManager* resources, const char* path, AudioSound* sound);
static bool demo_load_audio(ResourceManager* resources, DemoAudio* demo_audio);
static void demo_update_audio(AudioManager* audio, DemoAudio* demo_audio, float delta_seconds);
static void demo_draw(RendererState* renderer,
                      const GameState& game,
                      const RendererTextureHandle* textures);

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

    RendererTextureHandle textures[DEMO_TEXTURE_COUNT] = {};
    demo_load_textures(&resources, textures);

    AudioManager audio = {};
    DemoAudio demo_audio = {};
    if (audio_init(&audio))
    {
        demo_audio.ready = demo_load_audio(&resources, &demo_audio) &&
                           audio_play_sound(&audio, demo_audio.music, true);
    }

    while (!platform_should_quit(platform))
    {
        game_begin_frame(&game);
        platform_poll_events(&platform);

        float delta_seconds = platform_get_delta_seconds(&platform);
        game_update(&game, delta_seconds);
        demo_update_audio(&audio, &demo_audio, delta_seconds);

        demo_draw(&renderer, game, textures);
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

static void demo_draw(RendererState* renderer,
                      const GameState& game,
                      const RendererTextureHandle* textures)
{
    renderer_begin_frame(renderer, CLEAR_COLOR);
    renderer_draw_rgb_triangle(renderer, game.triangle_angle_radians);

    for (uint32_t index = 0; index < DEMO_TEXTURE_COUNT; ++index)
    {
        renderer_draw_texture(renderer, textures[index], DEMO_TEXTURES[index].rect);
    }

    for (const DemoText& text : DEMO_TEXTS)
    {
        font_draw_text(renderer, text.text, text.x, text.y, text.scale, text.color);
    }

    renderer_end_frame(renderer);
}
