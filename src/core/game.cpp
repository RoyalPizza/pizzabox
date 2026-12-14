#include "core/game.hpp"

bool game_init(GameState* game, const GameMemorySizes& memory_sizes)
{
    *game = {};

    if (!arena_init(&game->permanent_arena, memory_sizes.permanent_arena_size, "permanent"))
    {
        return false;
    }

    if (!arena_init(&game->frame_arena, memory_sizes.frame_arena_size, "frame"))
    {
        arena_shutdown(&game->permanent_arena);
        return false;
    }

    if (!arena_init(&game->level_arena, memory_sizes.level_arena_size, "level"))
    {
        arena_shutdown(&game->frame_arena);
        arena_shutdown(&game->permanent_arena);
        return false;
    }

    return true;
}

void game_shutdown(GameState* game)
{
    arena_shutdown(&game->level_arena);
    arena_shutdown(&game->frame_arena);
    arena_shutdown(&game->permanent_arena);
}

void game_begin_frame(GameState* game)
{
    arena_reset(&game->frame_arena);
}

void game_update(GameState* game, float delta_seconds)
{
    game->elapsed_seconds += delta_seconds;
}

void game_fixed_update(GameState* game)
{
    game->previous_triangle_angle_radians = game->triangle_angle_radians;
    game->triangle_angle_radians += GAME_FIXED_STEP_SECONDS;
}
