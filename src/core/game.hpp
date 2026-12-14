#pragma once

#include "memory/arena.hpp"

#include <stdint.h>

struct GameMemorySizes
{
    uint64_t permanent_arena_size;
    uint64_t frame_arena_size;
    uint64_t level_arena_size;
};

struct GameState
{
    Arena permanent_arena;
    Arena frame_arena;
    Arena level_arena;
    float elapsed_seconds;
    float triangle_angle_radians;
};

// Creates the game's arenas. Returns false if any arena can't be reserved.
bool game_init(GameState* game, const GameMemorySizes& memory_sizes);

// Frees the game's arenas.
void game_shutdown(GameState* game);

// Starts a frame: clears the frame arena.
void game_begin_frame(GameState* game);

// Advances the game by delta_seconds.
void game_update(GameState* game, float delta_seconds);
