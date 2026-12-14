#include "audio/audio.hpp"
#include "core/game.hpp"
#include "core/log.hpp"
#include "input/input.hpp"
#include "platform/platform.hpp"
#include "renderer/camera.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shapes.hpp"
#include "resources/resource_manager.hpp"
#include "ui/font.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

constexpr const char* WINDOW_TITLE = "pizzabox";
constexpr int32_t WINDOW_WIDTH = 1280;
constexpr int32_t WINDOW_HEIGHT = 720;

// The demo draws at half the window size, so every game pixel shows as 2x2 window pixels.
constexpr int32_t GAME_WIDTH = 640;
constexpr int32_t GAME_HEIGHT = 360;

// What the player can do in the demo, and the keys and gamepad controls for each.
enum class DemoAction : uint32_t
{
    PAN_LEFT,
    PAN_RIGHT,
    PAN_UP,
    PAN_DOWN,
    ZOOM_IN,
    ZOOM_OUT,
    QUIT,
    TOGGLE_VSYNC,
    TOGGLE_DEBUG_SHAPES,
    NEXT_WINDOW_MODE,
};

struct DemoKeyBinding
{
    DemoAction action;
    PlatformKey key;
};

struct DemoButtonBinding
{
    DemoAction action;
    PlatformGamepadButton button;
};

struct DemoAxisBinding
{
    DemoAction action;
    PlatformGamepadAxis axis;
    float direction;
};

constexpr DemoKeyBinding DEMO_KEY_BINDINGS[] = {
    { DemoAction::PAN_LEFT, PlatformKey::LEFT },
    { DemoAction::PAN_LEFT, PlatformKey::A },
    { DemoAction::PAN_RIGHT, PlatformKey::RIGHT },
    { DemoAction::PAN_RIGHT, PlatformKey::D },
    { DemoAction::PAN_UP, PlatformKey::UP },
    { DemoAction::PAN_UP, PlatformKey::W },
    { DemoAction::PAN_DOWN, PlatformKey::DOWN },
    { DemoAction::PAN_DOWN, PlatformKey::S },
    { DemoAction::QUIT, PlatformKey::ESCAPE },
    { DemoAction::TOGGLE_VSYNC, PlatformKey::V },
    { DemoAction::TOGGLE_DEBUG_SHAPES, PlatformKey::F1 },
    { DemoAction::NEXT_WINDOW_MODE, PlatformKey::F11 },
};

constexpr DemoButtonBinding DEMO_BUTTON_BINDINGS[] = {
    { DemoAction::PAN_LEFT, PlatformGamepadButton::DPAD_LEFT },
    { DemoAction::PAN_RIGHT, PlatformGamepadButton::DPAD_RIGHT },
    { DemoAction::PAN_UP, PlatformGamepadButton::DPAD_UP },
    { DemoAction::PAN_DOWN, PlatformGamepadButton::DPAD_DOWN },
    { DemoAction::ZOOM_IN, PlatformGamepadButton::RIGHT_SHOULDER },
    { DemoAction::ZOOM_OUT, PlatformGamepadButton::LEFT_SHOULDER },
    { DemoAction::TOGGLE_DEBUG_SHAPES, PlatformGamepadButton::BACK },
};

constexpr DemoAxisBinding DEMO_AXIS_BINDINGS[] = {
    { DemoAction::PAN_LEFT, PlatformGamepadAxis::LEFT_X, -1.0f },
    { DemoAction::PAN_RIGHT, PlatformGamepadAxis::LEFT_X, 1.0f },
    { DemoAction::PAN_UP, PlatformGamepadAxis::LEFT_Y, -1.0f },
    { DemoAction::PAN_DOWN, PlatformGamepadAxis::LEFT_Y, 1.0f },
};

// Arrows, WASD, the d-pad or the left stick pan the camera (the stick by how far it is pushed);
// the mouse wheel or the shoulder buttons zoom in whole steps.
constexpr float CAMERA_PAN_SPEED = 200.0f;
constexpr float CAMERA_MIN_ZOOM = 1.0f;
constexpr float CAMERA_MAX_ZOOM = 4.0f;
constexpr RendererPoint CAMERA_START = { 320.0f, 180.0f };
constexpr float MOUSE_MARKER_SIZE = 3.0f;
constexpr float MOUSE_MARKER_HALF = MOUSE_MARKER_SIZE / 2.0f;
constexpr RendererColor MOUSE_MARKER_COLOR = { 1.0f, 0.9f, 0.2f };

constexpr uint64_t MEGABYTE = 1024ull * 1024ull;
constexpr uint64_t PERMANENT_ARENA_SIZE = 64 * MEGABYTE;
constexpr uint64_t FRAME_ARENA_SIZE = 8 * MEGABYTE;
constexpr uint64_t LEVEL_ARENA_SIZE = 64 * MEGABYTE;

constexpr const char* RESOURCE_PACK_PATH = "data.pak";
constexpr RendererColor CLEAR_COLOR = { 0.05f, 0.06f, 0.08f };

// The demo draws the last block with this shader.
constexpr const char* DEMO_SHADER_PATH = "resources/shaders/shimmer.cso";
constexpr uint32_t DEMO_SHADED_TEXTURE = 2;

// The red block spins, the green block flips every second, every block casts a multiplied shadow
// and an additive glow pulses over the triangle.
constexpr uint32_t DEMO_SPINNING_TEXTURE = 0;
constexpr uint32_t DEMO_FLIPPING_TEXTURE = 1;
constexpr float DEMO_SPIN_SPEED = 0.5f;
constexpr float DEMO_FLIP_SECONDS = 1.0f;
constexpr float DEMO_SHADOW_OFFSET = 6.0f;
constexpr RendererColor DEMO_SHADOW_COLOR = { 0.35f, 0.35f, 0.45f, 1.0f };
constexpr RendererRect DEMO_GLOW_RECT = { 250.0f, 130.0f, 140.0f, 100.0f };
constexpr RendererColor DEMO_GLOW_COLOR = { 1.0f, 0.6f, 0.2f };
constexpr float DEMO_GLOW_SPEED = 2.0f;
constexpr float DEMO_GLOW_MAX_ALPHA = 0.35f;

// A round minimap in the top-right corner: the whole 640x360 world shrunk into a render target
// each frame, with a box for the main camera's view, then cut to a circle by a mask texture and
// the round_mask shader.
constexpr RendererRect MINIMAP_RECT = { 538.0f, 6.0f, 96.0f, 96.0f };
constexpr RendererCamera MINIMAP_CAMERA = { 320.0f, 180.0f, 0.15f };
constexpr RendererColor MINIMAP_BACKGROUND = { 0.02f, 0.03f, 0.05f, 1.0f };
constexpr float MINIMAP_BORDER = 2.0f;
constexpr RendererColor MINIMAP_BORDER_COLOR = { 0.5f, 0.55f, 0.65f };
constexpr float MINIMAP_VIEW_LINE = 1.0f;
constexpr RendererColor MINIMAP_VIEW_COLOR = { 1.0f, 0.9f, 0.2f };
constexpr const char* MINIMAP_SHADER_PATH = "resources/shaders/round_mask.cso";
constexpr int32_t MINIMAP_MASK_SIZE = 64;
constexpr float MINIMAP_MASK_SOFT_EDGE = 1.5f;
constexpr float CHANNEL_SCALE = 255.0f;
constexpr float PIXEL_CENTER = 0.5f;
constexpr uint32_t WHITE_RGB = 0x00ffffff;
constexpr uint32_t ALPHA_SHIFT = 24;

struct DemoMinimap
{
    RendererTextureHandle target;
    RendererTextureHandle mask;
    RendererShaderHandle shader;
};

// A flag on a pole at the top of the world: a grid mesh of the blue block, rippling with time,
// held still where it meets the pole.
constexpr RendererRect DEMO_FLAG_RECT = { 380.0f, 30.0f, 96.0f, 48.0f };
constexpr RendererRect DEMO_POLE_RECT = { 376.0f, 26.0f, 4.0f, 90.0f };
constexpr RendererColor DEMO_POLE_COLOR = { 0.6f, 0.5f, 0.4f };
constexpr uint32_t DEMO_FLAG_COLUMNS = 12;
constexpr uint32_t DEMO_FLAG_ROWS = 4;
constexpr uint32_t DEMO_FLAG_VERTICES = (DEMO_FLAG_COLUMNS + 1) * (DEMO_FLAG_ROWS + 1);
constexpr uint32_t DEMO_FLAG_INDICES = DEMO_FLAG_COLUMNS * DEMO_FLAG_ROWS * 6;
constexpr float DEMO_FLAG_WAVE_HEIGHT = 5.0f;
constexpr float DEMO_FLAG_WAVE_SPEED = 4.0f;
constexpr float DEMO_FLAG_WAVE_LENGTH = 7.0f;

// F1 shows debug shapes: box outlines, a ring around the triangle, a line to the mouse.
constexpr RendererColor DEBUG_SHAPE_COLOR = { 0.2f, 1.0f, 0.4f };
constexpr float DEBUG_LINE_THICKNESS = 1.0f;
constexpr float DEBUG_TRIANGLE_RADIUS = 110.0f;

// A screen-space panel in the bottom-right corner whose lines scroll up through a scissor.
constexpr RendererRect DEMO_PANEL_RECT = { 456.0f, 248.0f, 176.0f, 104.0f };
constexpr RendererColor DEMO_PANEL_COLOR = { 0.1f, 0.12f, 0.16f, 0.9f };
constexpr float DEMO_PANEL_PADDING = 6.0f;
constexpr float DEMO_PANEL_LINE_HEIGHT = 12.0f;
constexpr float DEMO_PANEL_SCROLL_SPEED = 12.0f;
constexpr RendererColor DEMO_PANEL_TEXT_COLOR = { 0.75f, 0.95f, 0.8f };
constexpr const char* DEMO_PANEL_LINES[] = {
    "SCISSOR CLIPS THIS LIST",
    "BATCHED QUADS",
    "CUSTOM SHADERS",
    "CAMERA AND ZOOM",
    "FIXED 640X360 GAME",
    "FLIP AND ROTATE",
    "ADDITIVE GLOW",
    "MULTIPLY SHADOWS",
    "ARROWS PAN, WHEEL ZOOMS",
    "V TOGGLES VSYNC",
    "F1 SHOWS DEBUG SHAPES",
    "F11 CYCLES FULLSCREEN",
    "GAMEPADS WORK TOO",
};
constexpr uint32_t DEMO_PANEL_LINE_COUNT = sizeof(DEMO_PANEL_LINES) / sizeof(DEMO_PANEL_LINES[0]);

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
constexpr float STATS_X = 4.0f;
constexpr float STATS_Y = 4.0f;
constexpr float STATS_SCALE = 1.0f;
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
    { "resources/textures/block_red.ppm", { 80.0f, 110.0f, 96.0f, 96.0f } },
    { "resources/textures/block_green.ppm", { 272.0f, 110.0f, 96.0f, 96.0f } },
    { "resources/textures/block_blue.ppm", { 464.0f, 110.0f, 96.0f, 96.0f } },
};

// The triangle's corners in pixels around its center, before rotation.
constexpr uint32_t TRIANGLE_CORNERS = 3;
constexpr RendererPoint DEMO_TRIANGLE_CENTER = { 320.0f, 180.0f };
constexpr RendererPoint DEMO_TRIANGLE_POINTS[TRIANGLE_CORNERS] = {
    { 0.0f, -100.0f },
    { 175.0f, 80.0f },
    { -175.0f, 80.0f },
};
constexpr RendererColor DEMO_TRIANGLE_COLORS[TRIANGLE_CORNERS] = {
    { 1.0f, 0.0f, 0.0f },
    { 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.35f, 1.0f },
};

constexpr DemoText DEMO_TEXTS[] = {
    { "HELLO WORLD", 56.0f, 36.0f, 4.0f, { 1.0f, 0.92f, 0.32f } },
    { "HELLO WORLD", 210.0f, 260.0f, 2.0f, { 0.38f, 0.86f, 1.0f } },
    { "HELLO WORLD", 380.0f, 300.0f, 1.0f, { 0.9f, 0.5f, 1.0f } },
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
static void demo_next_window_mode(PlatformState* platform, RendererState* renderer);
static void demo_update_stats(DemoStats* stats, const RendererState& renderer, double seconds);
static void demo_bind_actions(InputState* input);
static void demo_update_camera(RendererCamera* camera,
                               const InputState& input,
                               float mouse_wheel,
                               float delta_seconds);
static void demo_draw_panel(RendererState* renderer, const Font& font, float seconds);
static void demo_draw_flag(RendererState* renderer, RendererTextureHandle texture, float seconds);
static void demo_draw(RendererState* renderer,
                      const Font& font,
                      const GameState& game,
                      float step_blend,
                      const RendererTextureHandle* textures,
                      RendererShaderHandle shimmer,
                      const RendererCamera& camera,
                      RendererPoint mouse_world,
                      const DemoMinimap& minimap,
                      bool debug_shapes,
                      const DemoStats& stats);
static void demo_draw_debug_shapes(RendererState* renderer, RendererPoint mouse_world);
static void demo_draw_world(RendererState* renderer,
                            const Font& font,
                            const GameState& game,
                            float step_blend,
                            const RendererTextureHandle* textures,
                            RendererShaderHandle shimmer);
static RendererTextureHandle demo_create_circle_mask(RendererState* renderer);
static void demo_draw_minimap_view(RendererState* renderer, const RendererCamera& camera);
static void demo_draw_minimap(RendererState* renderer, const DemoMinimap& minimap);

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
    renderer_description.game_width = GAME_WIDTH;
    renderer_description.game_height = GAME_HEIGHT;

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

    // Without the render target there is no minimap; without the mask or shader it is square.
    DemoMinimap minimap = {};
    minimap.target = renderer_create_render_target(&renderer, (int32_t)MINIMAP_RECT.width,
                                                   (int32_t)MINIMAP_RECT.height);
    minimap.mask = demo_create_circle_mask(&renderer);
    minimap.shader = resource_manager_load_shader(&resources, MINIMAP_SHADER_PATH);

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
    RendererCamera camera = { CAMERA_START.x, CAMERA_START.y, CAMERA_MIN_ZOOM };
    bool vsync = true;
    bool debug_shapes = false;
    InputState input = {};
    demo_bind_actions(&input);

    while (true)
    {
        renderer_wait_for_frame(&renderer);
        platform_poll_events(&platform);
        input_update(&input, platform);
        if (platform_should_quit(platform) || input_is_pressed(input, (uint32_t)DemoAction::QUIT))
        {
            break;
        }

        if (input_is_pressed(input, (uint32_t)DemoAction::TOGGLE_VSYNC))
        {
            vsync = !vsync;
            renderer_set_vsync(&renderer, vsync);
            log_info("Vsync %s", vsync ? "on" : "off");
        }

        if (input_is_pressed(input, (uint32_t)DemoAction::TOGGLE_DEBUG_SHAPES))
        {
            debug_shapes = !debug_shapes;
        }

        // Cycles windowed, borderless fullscreen and exclusive fullscreen.
        if (input_is_pressed(input, (uint32_t)DemoAction::NEXT_WINDOW_MODE))
        {
            demo_next_window_mode(&platform, &renderer);
        }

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

        // Physics runs in fixed steps, then the rest of the game once per frame. Drawing blends
        // between the last two physics steps.
        game_begin_frame(&game);
        step_accumulator += delta_seconds;
        while (step_accumulator >= GAME_FIXED_STEP_SECONDS)
        {
            game_fixed_update(&game);
            step_accumulator -= GAME_FIXED_STEP_SECONDS;
        }
        game_update(&game, delta_seconds);

        demo_update_audio(&audio, &demo_audio, delta_seconds);
        demo_update_stats(&stats, renderer, delta_seconds);
        demo_update_camera(&camera, input, platform.input.mouse_wheel, delta_seconds);

        // The mouse is in window pixels: undo the scaling to game pixels, then the camera.
        int32_t game_width = 0;
        int32_t game_height = 0;
        renderer_get_game_size(renderer, &game_width, &game_height);
        RendererPoint mouse_window = { (float)platform.input.mouse_x,
                                       (float)platform.input.mouse_y };
        RendererPoint mouse_game = renderer_window_to_game(renderer, mouse_window);
        RendererPoint mouse_world = camera_game_to_world(camera, game_width, game_height,
                                                         mouse_game);

        float step_blend = step_accumulator / GAME_FIXED_STEP_SECONDS;
        demo_draw(&renderer, font, game, step_blend, textures, shimmer, camera, mouse_world,
                  minimap, debug_shapes, stats);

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

static void demo_next_window_mode(PlatformState* platform, RendererState* renderer)
{
    PlatformWindowMode mode = PlatformWindowMode::WINDOWED;
    switch (platform->window_mode)
    {
        case PlatformWindowMode::WINDOWED:
            mode = PlatformWindowMode::BORDERLESS_FULLSCREEN;
            break;

        case PlatformWindowMode::BORDERLESS_FULLSCREEN:
            mode = PlatformWindowMode::EXCLUSIVE_FULLSCREEN;
            break;

        case PlatformWindowMode::EXCLUSIVE_FULLSCREEN:
            mode = PlatformWindowMode::WINDOWED;
            break;
    }

    // The renderer first: leaving exclusive fullscreen must happen before the platform puts the
    // window back, or DXGI restores its own saved window over it.
    renderer_set_exclusive_fullscreen(renderer, mode == PlatformWindowMode::EXCLUSIVE_FULLSCREEN);
    platform_set_window_mode(platform, mode);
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

static void demo_bind_actions(InputState* input)
{
    for (const DemoKeyBinding& binding : DEMO_KEY_BINDINGS)
    {
        input_bind_key(input, (uint32_t)binding.action, binding.key);
    }

    for (const DemoButtonBinding& binding : DEMO_BUTTON_BINDINGS)
    {
        input_bind_gamepad_button(input, (uint32_t)binding.action, binding.button);
    }

    for (const DemoAxisBinding& binding : DEMO_AXIS_BINDINGS)
    {
        input_bind_gamepad_axis(input, (uint32_t)binding.action, binding.axis, binding.direction);
    }
}

static void demo_update_camera(RendererCamera* camera,
                               const InputState& input,
                               float mouse_wheel,
                               float delta_seconds)
{
    // Keys give 1; the stick gives how far it is pushed, so it pans slower near the center.
    float step = CAMERA_PAN_SPEED * delta_seconds / camera->zoom;
    float right = input_get_value(input, (uint32_t)DemoAction::PAN_RIGHT) -
                  input_get_value(input, (uint32_t)DemoAction::PAN_LEFT);
    float down = input_get_value(input, (uint32_t)DemoAction::PAN_DOWN) -
                 input_get_value(input, (uint32_t)DemoAction::PAN_UP);
    camera->x += right * step;
    camera->y += down * step;

    // Whole zoom steps keep pixel art even.
    bool zoom_in = mouse_wheel > 0.0f || input_is_pressed(input, (uint32_t)DemoAction::ZOOM_IN);
    bool zoom_out = mouse_wheel < 0.0f || input_is_pressed(input, (uint32_t)DemoAction::ZOOM_OUT);
    if (zoom_in && camera->zoom < CAMERA_MAX_ZOOM)
    {
        camera->zoom += 1.0f;
    }
    else if (zoom_out && camera->zoom > CAMERA_MIN_ZOOM)
    {
        camera->zoom -= 1.0f;
    }
}

static void demo_draw(RendererState* renderer,
                      const Font& font,
                      const GameState& game,
                      float step_blend,
                      const RendererTextureHandle* textures,
                      RendererShaderHandle shimmer,
                      const RendererCamera& camera,
                      RendererPoint mouse_world,
                      const DemoMinimap& minimap,
                      bool debug_shapes,
                      const DemoStats& stats)
{
    renderer_begin_frame(renderer, CLEAR_COLOR);

    // The minimap: the whole world at a quarter size, drawn into its own texture first.
    if (minimap.target.value != 0)
    {
        renderer_set_render_target(renderer, minimap.target);
        renderer_clear(renderer, MINIMAP_BACKGROUND);
        renderer_set_camera(renderer, MINIMAP_CAMERA);
        demo_draw_world(renderer, font, game, step_blend, textures, shimmer);
        demo_draw_minimap_view(renderer, camera);
        renderer_set_render_target(renderer, RendererTextureHandle{});
    }

    renderer_set_camera(renderer, camera);
    demo_draw_world(renderer, font, game, step_blend, textures, shimmer);
    if (debug_shapes)
    {
        demo_draw_debug_shapes(renderer, mouse_world);
    }

    float marker_half = MOUSE_MARKER_HALF;
    RendererRect marker = { mouse_world.x - marker_half,
                            mouse_world.y - marker_half,
                            MOUSE_MARKER_SIZE,
                            MOUSE_MARKER_SIZE };
    renderer_draw_rect(renderer, marker, MOUSE_MARKER_COLOR);

    // The stats line, the panel and the minimap stay put while the camera moves.
    renderer_set_screen_space(renderer);
    demo_draw_panel(renderer, font, game.elapsed_seconds);
    if (minimap.target.value != 0)
    {
        demo_draw_minimap(renderer, minimap);
    }
    font_draw_text(renderer, font, stats.text, STATS_X, STATS_Y, STATS_SCALE, STATS_COLOR);

    renderer_end_frame(renderer);
}

// Draws the demo world: triangle, shadows, blocks, glow and text, in world pixels.
static void demo_draw_world(RendererState* renderer,
                            const Font& font,
                            const GameState& game,
                            float step_blend,
                            const RendererTextureHandle* textures,
                            RendererShaderHandle shimmer)
{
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

    renderer_set_blend_mode(renderer, RendererBlendMode::MULTIPLY);
    for (const DemoTexture& block : DEMO_TEXTURES)
    {
        RendererRect shadow = block.rect;
        shadow.x += DEMO_SHADOW_OFFSET;
        shadow.y += DEMO_SHADOW_OFFSET;
        renderer_draw_rect(renderer, shadow, DEMO_SHADOW_COLOR);
    }
    renderer_set_blend_mode(renderer, RendererBlendMode::ALPHA);

    for (uint32_t index = 0; index < DEMO_TEXTURE_COUNT; ++index)
    {
        RendererSprite sprite = {};
        sprite.texture = textures[index];
        sprite.rect = DEMO_TEXTURES[index].rect;

        if (index == DEMO_SPINNING_TEXTURE)
        {
            sprite.rotation = game.elapsed_seconds * DEMO_SPIN_SPEED;
        }

        if (index == DEMO_FLIPPING_TEXTURE)
        {
            sprite.flip_x = ((int32_t)(game.elapsed_seconds / DEMO_FLIP_SECONDS) % 2) == 1;
        }

        if (index == DEMO_SHADED_TEXTURE)
        {
            RendererShaderParameters parameters = {};
            parameters.values[0] = game.elapsed_seconds;
            renderer_set_shader(renderer, shimmer);
            renderer_set_shader_parameters(renderer, parameters);
        }

        renderer_draw_sprite(renderer, sprite);
        renderer_set_shader(renderer, RendererShaderHandle{});
    }

    RendererColor glow = DEMO_GLOW_COLOR;
    float pulse = 0.5f + 0.5f * sinf(game.elapsed_seconds * DEMO_GLOW_SPEED);
    glow.alpha = DEMO_GLOW_MAX_ALPHA * pulse;
    renderer_set_blend_mode(renderer, RendererBlendMode::ADDITIVE);
    renderer_draw_rect(renderer, DEMO_GLOW_RECT, glow);
    renderer_set_blend_mode(renderer, RendererBlendMode::ALPHA);

    for (const DemoText& text : DEMO_TEXTS)
    {
        font_draw_text(renderer, font, text.text, text.x, text.y, text.scale, text.color);
    }

    demo_draw_flag(renderer, textures[DEMO_SHADED_TEXTURE], game.elapsed_seconds);
}

// A soft-edged white circle filling the texture, for the round_mask shader. SMOOTH, so the edge
// stays soft when drawn bigger.
static RendererTextureHandle demo_create_circle_mask(RendererState* renderer)
{
    uint32_t pixels[MINIMAP_MASK_SIZE * MINIMAP_MASK_SIZE];
    float center = (float)MINIMAP_MASK_SIZE / 2.0f;

    for (int32_t y = 0; y < MINIMAP_MASK_SIZE; ++y)
    {
        for (int32_t x = 0; x < MINIMAP_MASK_SIZE; ++x)
        {
            float dx = (float)x + PIXEL_CENTER - center;
            float dy = (float)y + PIXEL_CENTER - center;
            float inside = (center - sqrtf(dx * dx + dy * dy)) / MINIMAP_MASK_SOFT_EDGE;
            float alpha = fminf(fmaxf(inside, 0.0f), 1.0f);
            uint32_t alpha_byte = (uint32_t)(alpha * CHANNEL_SCALE + PIXEL_CENTER);
            pixels[y * MINIMAP_MASK_SIZE + x] = WHITE_RGB | (alpha_byte << ALPHA_SHIFT);
        }
    }

    RendererTextureDescription description = {};
    description.width = MINIMAP_MASK_SIZE;
    description.height = MINIMAP_MASK_SIZE;
    description.pixels = pixels;
    description.filter = RendererTextureFilter::SMOOTH;
    return renderer_create_texture(renderer, description);
}

// Draws the main camera's view as a box, in world pixels, inside the minimap's render target.
static void demo_draw_minimap_view(RendererState* renderer, const RendererCamera& camera)
{
    int32_t game_width = 0;
    int32_t game_height = 0;
    renderer_get_game_size(*renderer, &game_width, &game_height);
    RendererRect view = camera_get_view(camera, game_width, game_height);

    // One minimap pixel thick, whatever the minimap's zoom.
    float line = MINIMAP_VIEW_LINE / MINIMAP_CAMERA.zoom;
    float right = view.x + view.width - line;
    float bottom = view.y + view.height - line;
    renderer_draw_rect(renderer, RendererRect{ view.x, view.y, view.width, line },
                       MINIMAP_VIEW_COLOR);
    renderer_draw_rect(renderer, RendererRect{ view.x, bottom, view.width, line },
                       MINIMAP_VIEW_COLOR);
    renderer_draw_rect(renderer, RendererRect{ view.x, view.y, line, view.height },
                       MINIMAP_VIEW_COLOR);
    renderer_draw_rect(renderer, RendererRect{ right, view.y, line, view.height },
                       MINIMAP_VIEW_COLOR);
}

// Draws the minimap cut to a circle, on a slightly bigger circle as its border.
static void demo_draw_minimap(RendererState* renderer, const DemoMinimap& minimap)
{
    RendererRect border = MINIMAP_RECT;
    border.x -= MINIMAP_BORDER;
    border.y -= MINIMAP_BORDER;
    border.width += 2.0f * MINIMAP_BORDER;
    border.height += 2.0f * MINIMAP_BORDER;

    renderer_set_shader(renderer, minimap.shader);
    renderer_set_shader_textures(renderer, &minimap.mask, 1);
    renderer_draw_rect(renderer, border, MINIMAP_BORDER_COLOR);
    renderer_draw_texture(renderer, minimap.target, MINIMAP_RECT);
    renderer_set_shader_textures(renderer, nullptr, 0);
    renderer_set_shader(renderer, RendererShaderHandle{});
}

// The list is drawn twice, one copy below the other, so it scrolls without a gap; the scissor
// cuts off whatever is outside the panel's inner area.
static void demo_draw_panel(RendererState* renderer, const Font& font, float seconds)
{
    renderer_draw_rect(renderer, DEMO_PANEL_RECT, DEMO_PANEL_COLOR);

    RendererRect inner = DEMO_PANEL_RECT;
    inner.x += DEMO_PANEL_PADDING;
    inner.y += DEMO_PANEL_PADDING;
    inner.width -= 2.0f * DEMO_PANEL_PADDING;
    inner.height -= 2.0f * DEMO_PANEL_PADDING;

    float list_height = (float)DEMO_PANEL_LINE_COUNT * DEMO_PANEL_LINE_HEIGHT;
    float scroll = fmodf(seconds * DEMO_PANEL_SCROLL_SPEED, list_height);

    renderer_set_scissor(renderer, inner);
    for (uint32_t copy = 0; copy < 2; ++copy)
    {
        for (uint32_t line = 0; line < DEMO_PANEL_LINE_COUNT; ++line)
        {
            float y = inner.y - scroll + (float)copy * list_height +
                      (float)line * DEMO_PANEL_LINE_HEIGHT;
            font_draw_text(renderer, font, DEMO_PANEL_LINES[line], inner.x, y, 1.0f,
                           DEMO_PANEL_TEXT_COLOR);
        }
    }
    renderer_clear_scissor(renderer);
}

// The flag is a grid of vertices; each moves up and down on a wave that grows from the pole
// outward, and each grid cell is two triangles.
static void demo_draw_flag(RendererState* renderer, RendererTextureHandle texture, float seconds)
{
    renderer_draw_rect(renderer, DEMO_POLE_RECT, DEMO_POLE_COLOR);

    RendererVertex vertices[DEMO_FLAG_VERTICES];
    uint16_t indices[DEMO_FLAG_INDICES];
    uint32_t stride = DEMO_FLAG_COLUMNS + 1;

    for (uint32_t row = 0; row <= DEMO_FLAG_ROWS; ++row)
    {
        for (uint32_t column = 0; column <= DEMO_FLAG_COLUMNS; ++column)
        {
            float u = (float)column / (float)DEMO_FLAG_COLUMNS;
            float v = (float)row / (float)DEMO_FLAG_ROWS;
            float wave = sinf(seconds * DEMO_FLAG_WAVE_SPEED - u * DEMO_FLAG_WAVE_LENGTH);

            RendererVertex& vertex = vertices[row * stride + column];
            vertex.x = DEMO_FLAG_RECT.x + u * DEMO_FLAG_RECT.width;
            vertex.y = DEMO_FLAG_RECT.y + v * DEMO_FLAG_RECT.height +
                       wave * DEMO_FLAG_WAVE_HEIGHT * u;
            vertex.u = u;
            vertex.v = v;

            // Darker in the wave's troughs, like folds catching less light.
            float shade = 0.8f + 0.2f * wave;
            vertex.color = RendererColor{ shade, shade, shade, 1.0f };
        }
    }

    uint32_t index = 0;
    for (uint32_t row = 0; row < DEMO_FLAG_ROWS; ++row)
    {
        for (uint32_t column = 0; column < DEMO_FLAG_COLUMNS; ++column)
        {
            uint16_t top_left = (uint16_t)(row * stride + column);
            uint16_t top_right = (uint16_t)(top_left + 1);
            uint16_t bottom_left = (uint16_t)(top_left + stride);
            uint16_t bottom_right = (uint16_t)(bottom_left + 1);
            indices[index++] = top_left;
            indices[index++] = top_right;
            indices[index++] = bottom_right;
            indices[index++] = top_left;
            indices[index++] = bottom_right;
            indices[index++] = bottom_left;
        }
    }

    renderer_draw_mesh(renderer, texture, vertices, DEMO_FLAG_VERTICES, indices,
                       DEMO_FLAG_INDICES);
}

// Outlines the blocks, rings the triangle and joins its center to the mouse, in world pixels.
static void demo_draw_debug_shapes(RendererState* renderer, RendererPoint mouse_world)
{
    for (const DemoTexture& block : DEMO_TEXTURES)
    {
        shapes_draw_rect_outline(renderer, block.rect, DEBUG_LINE_THICKNESS, DEBUG_SHAPE_COLOR);
    }

    shapes_draw_circle_outline(renderer, DEMO_TRIANGLE_CENTER, DEBUG_TRIANGLE_RADIUS,
                               DEBUG_LINE_THICKNESS, DEBUG_SHAPE_COLOR);
    shapes_draw_line(renderer, DEMO_TRIANGLE_CENTER, mouse_world, DEBUG_LINE_THICKNESS,
                     DEBUG_SHAPE_COLOR);
}
