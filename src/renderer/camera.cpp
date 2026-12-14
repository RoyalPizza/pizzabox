#include "renderer/camera.hpp"

#include "renderer/renderer.hpp"

#include <assert.h>
#include <stdint.h>

constexpr float HALF = 0.5f;

static float camera_zoom(const RendererCamera& camera);

RendererPoint camera_world_to_game(const RendererCamera& camera,
                                   int32_t game_width,
                                   int32_t game_height,
                                   RendererPoint world_point)
{
    float zoom = camera_zoom(camera);
    RendererPoint game_point = {};
    game_point.x = (world_point.x - camera.x) * zoom + (float)game_width * HALF;
    game_point.y = (world_point.y - camera.y) * zoom + (float)game_height * HALF;
    return game_point;
}

RendererPoint camera_game_to_world(const RendererCamera& camera,
                                   int32_t game_width,
                                   int32_t game_height,
                                   RendererPoint game_point)
{
    float zoom = camera_zoom(camera);
    RendererPoint world_point = {};
    world_point.x = (game_point.x - (float)game_width * HALF) / zoom + camera.x;
    world_point.y = (game_point.y - (float)game_height * HALF) / zoom + camera.y;
    return world_point;
}

RendererRect camera_get_view(const RendererCamera& camera,
                             int32_t game_width,
                             int32_t game_height)
{
    RendererPoint top_left = camera_game_to_world(camera, game_width, game_height,
                                                  RendererPoint{ 0.0f, 0.0f });
    float zoom = camera_zoom(camera);

    RendererRect view = {};
    view.x = top_left.x;
    view.y = top_left.y;
    view.width = (float)game_width / zoom;
    view.height = (float)game_height / zoom;
    return view;
}

bool camera_is_visible(const RendererCamera& camera,
                       int32_t game_width,
                       int32_t game_height,
                       RendererRect world_rect)
{
    RendererRect view = camera_get_view(camera, game_width, game_height);
    return world_rect.x < view.x + view.width && world_rect.x + world_rect.width > view.x &&
           world_rect.y < view.y + view.height && world_rect.y + world_rect.height > view.y;
}

// A zoom of 0 or less is a mistake; it is treated as 1 in release builds.
static float camera_zoom(const RendererCamera& camera)
{
    assert(camera.zoom > 0.0f);
    return camera.zoom > 0.0f ? camera.zoom : 1.0f;
}
