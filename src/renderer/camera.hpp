#pragma once

#include "renderer/renderer.hpp"

#include <stdint.h>

// Camera math between world pixels and game pixels. Game pixels are the game resolution: (0, 0)
// is the top-left of the view. The camera's x and y are the world pixel at the view's center;
// zoom 2 shows every world pixel as 2x2 game pixels. Nothing here depends on the GPU.

// Returns where a world point lands in game pixels.
RendererPoint camera_world_to_game(const RendererCamera& camera,
                                   int32_t game_width,
                                   int32_t game_height,
                                   RendererPoint world_point);

// Returns the world point under a game pixel position, e.g. the mouse.
RendererPoint camera_game_to_world(const RendererCamera& camera,
                                   int32_t game_width,
                                   int32_t game_height,
                                   RendererPoint game_point);

// Returns the part of the world the camera shows, for skipping what is off screen.
RendererRect camera_get_view(const RendererCamera& camera,
                             int32_t game_width,
                             int32_t game_height);

// Returns whether a world rectangle is at least partly inside the view.
bool camera_is_visible(const RendererCamera& camera,
                       int32_t game_width,
                       int32_t game_height,
                       RendererRect world_rect);
