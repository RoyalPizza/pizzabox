#pragma once

#include "memory/arena.hpp"

#include <stdint.h>

// Physics advances in fixed steps of this length (60 per second), whatever the frame rate.
constexpr float GAME_FIXED_STEP_SECONDS = 1.0f / 60.0f;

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
    float previous_triangle_angle_radians;
};

// Creates the game's arenas. Returns false if any arena can't be reserved.
bool game_init(GameState* game, const GameMemorySizes& memory_sizes);

// Frees the game's arenas.
void game_shutdown(GameState* game);

// Starts a frame: clears the frame arena.
void game_begin_frame(GameState* game);

// Runs once per frame, after the frame's fixed steps: most game code (input, movement, camera,
// UI, animation). delta_seconds is the frame's length.
void game_update(GameState* game, float delta_seconds);

// Runs at a fixed 60 per second, in steps of GAME_FIXED_STEP_SECONDS: physics. A frame runs as
// many steps as fit its time (none on fast frames, several on slow ones); drawing blends the last
// two steps.
void game_fixed_update(GameState* game);
