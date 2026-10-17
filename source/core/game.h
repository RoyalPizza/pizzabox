#ifndef PIZZABOX_GAME_H
#define PIZZABOX_GAME_H

#include "common.h"
#include "../memory/arena.h"

struct Game_Memory_Config
{
    u64 permanent_arena_size;
    u64 frame_arena_size;
    u64 level_arena_size;
};

struct Game_State
{
    Arena permanent_arena;
    Arena frame_arena;
    Arena level_arena;
    f32 elapsed_seconds;
    f32 triangle_angle_radians;
};

bool Game_Init(Game_State* game, const Game_Memory_Config* memory_config);
void Game_Shutdown(Game_State* game);
void Game_BeginFrame(Game_State* game);
void Game_Update(Game_State* game, f32 delta_seconds);

#endif
