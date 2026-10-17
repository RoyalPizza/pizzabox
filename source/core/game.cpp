#include "game.h"

bool Game_Init(Game_State* game, const Game_Memory_Config* memory_config)
{
    *game = {};

    if (!Arena_Init(&game->permanent_arena, memory_config->permanent_arena_size, "permanent"))
    {
        return false;
    }

    if (!Arena_Init(&game->frame_arena, memory_config->frame_arena_size, "frame"))
    {
        Arena_Shutdown(&game->permanent_arena);
        return false;
    }

    if (!Arena_Init(&game->level_arena, memory_config->level_arena_size, "level"))
    {
        Arena_Shutdown(&game->frame_arena);
        Arena_Shutdown(&game->permanent_arena);
        return false;
    }

    game->elapsed_seconds = 0.0f;
    game->triangle_angle_radians = 0.0f;
    return true;
}

void Game_Shutdown(Game_State* game)
{
    Arena_Shutdown(&game->level_arena);
    Arena_Shutdown(&game->frame_arena);
    Arena_Shutdown(&game->permanent_arena);
}

void Game_BeginFrame(Game_State* game)
{
    Arena_Reset(&game->frame_arena);
}

void Game_Update(Game_State* game, f32 delta_seconds)
{
    f32* scratch_delta_seconds = ARENA_ALLOC_STRUCT(&game->frame_arena, f32, "game_update_scratch");
    if (scratch_delta_seconds)
    {
        *scratch_delta_seconds = delta_seconds;
        delta_seconds = *scratch_delta_seconds;
    }

    game->elapsed_seconds += delta_seconds;
    game->triangle_angle_radians += delta_seconds;
}
