#include "core/game.h"
#include "core/log.h"
#include "audio/audio.h"
#include "platform/platform.h"
#include "renderer/renderer.h"
#include "resources/resource_manager.h"
#include "ui/font.h"

int main(int, char**)
{
    Platform_Api platform_api = Platform_GetWin32Api();
    Renderer_Api renderer_api = Renderer_GetDirectx11Api();

    Platform_State platform = {};
    Platform_Desc platform_desc = {};
    platform_desc.title = "pizzabox";
    platform_desc.width = 1280;
    platform_desc.height = 720;

    if (!platform_api.init(&platform, &platform_desc))
    {
        LOG_ERROR("Platform initialization failed");
        return 1;
    }

    Renderer_State renderer = {};
    Renderer_Desc renderer_desc = {};
    renderer_desc.native_window = platform.window_handle;
    renderer_desc.width = platform.width;
    renderer_desc.height = platform.height;

    if (!renderer_api.init(&renderer, &renderer_desc))
    {
        LOG_ERROR("Renderer initialization failed");
        platform_api.shutdown(&platform);
        return 1;
    }

    Game_State game = {};
    Game_Memory_Config memory_config = {};
    memory_config.permanent_arena_size = 64ull * 1024ull * 1024ull;
    memory_config.frame_arena_size = 8ull * 1024ull * 1024ull;
    memory_config.level_arena_size = 64ull * 1024ull * 1024ull;

    if (!Game_Init(&game, &memory_config))
    {
        LOG_ERROR("Game initialization failed");
        renderer_api.shutdown(&renderer);
        platform_api.shutdown(&platform);
        return 1;
    }

    Resource_Manager resources = {};
    Resource_Manager_Init(&resources, &game.permanent_arena, &renderer_api, &renderer, "data.pak");

    Renderer_Texture_Handle texture_a = Resource_LoadTexture(&resources, "resources/textures/block_red.ppm");
    Renderer_Texture_Handle texture_b = Resource_LoadTexture(&resources, "resources/textures/block_green.ppm");
    Renderer_Texture_Handle texture_c = Resource_LoadTexture(&resources, "resources/textures/block_blue.ppm");

    Audio_Manager audio = {};
    Audio_Sound music = {};
    Audio_Sound sfx_a = {};
    Audio_Sound sfx_b = {};
    bool audio_ready = Audio_Init(&audio);

    if (audio_ready)
    {
        const u8* music_data = 0;
        const u8* sfx_a_data = 0;
        const u8* sfx_b_data = 0;
        u64 music_size = 0;
        u64 sfx_a_size = 0;
        u64 sfx_b_size = 0;

        audio_ready =
            Resource_LoadAudio(&resources, "resources/audio/music_loop.wav", &music_data, &music_size) &&
            Resource_LoadAudio(&resources, "resources/audio/sfx_a.wav", &sfx_a_data, &sfx_a_size) &&
            Resource_LoadAudio(&resources, "resources/audio/sfx_b.wav", &sfx_b_data, &sfx_b_size) &&
            Audio_LoadWav(&music, music_data, music_size) &&
            Audio_LoadWav(&sfx_a, sfx_a_data, sfx_a_size) &&
            Audio_LoadWav(&sfx_b, sfx_b_data, sfx_b_size);

        if (audio_ready)
        {
            Audio_PlaySound(&audio, &music, true);
        }
    }

    f32 sfx_timer = 0.0f;
    u32 sfx_index = 0;

    while (!platform_api.should_quit(&platform))
    {
        Game_BeginFrame(&game);
        platform_api.poll_events(&platform);

        f32 delta_seconds = platform_api.get_delta_seconds(&platform);
        Game_Update(&game, delta_seconds);

        if (audio_ready)
        {
            sfx_timer += delta_seconds;
            if (sfx_timer >= 1.5f)
            {
                sfx_timer = 0.0f;
                Audio_PlaySound(&audio, (sfx_index & 1) ? &sfx_a : &sfx_b, false);
                sfx_index += 1;
            }
        }

        renderer_api.begin_frame(&renderer, 0.05f, 0.06f, 0.08f);
        renderer_api.draw_rgb_triangle(&renderer, game.triangle_angle_radians);
        renderer_api.draw_texture(&renderer, texture_a, 160.0f, 220.0f, 192.0f, 192.0f);
        renderer_api.draw_texture(&renderer, texture_b, 544.0f, 220.0f, 192.0f, 192.0f);
        renderer_api.draw_texture(&renderer, texture_c, 928.0f, 220.0f, 192.0f, 192.0f);
        Font_DrawText(&renderer_api, &renderer, "HELLO WORLD", 112.0f, 72.0f, 8.0f, { 1.0f, 0.92f, 0.32f });
        Font_DrawText(&renderer_api, &renderer, "HELLO WORLD", 420.0f, 520.0f, 4.0f, { 0.38f, 0.86f, 1.0f });
        Font_DrawText(&renderer_api, &renderer, "HELLO WORLD", 760.0f, 600.0f, 3.0f, { 0.9f, 0.5f, 1.0f });
        renderer_api.end_frame(&renderer);
    }

    Audio_Shutdown(&audio);
    Game_Shutdown(&game);
    renderer_api.shutdown(&renderer);
    platform_api.shutdown(&platform);
    return 0;
}
