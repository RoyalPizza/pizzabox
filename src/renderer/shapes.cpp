#include "renderer/shapes.hpp"

#include "renderer/renderer.hpp"

#include <math.h>
#include <stdint.h>

constexpr float TWO_PI = 6.28318530718f;
constexpr float HALF = 0.5f;

// About one circle segment per 4 pixels of edge, between these limits.
constexpr float CIRCLE_PIXELS_PER_SEGMENT = 4.0f;
constexpr uint32_t CIRCLE_MIN_SEGMENTS = 12;
constexpr uint32_t CIRCLE_MAX_SEGMENTS = 64;

constexpr uint32_t QUAD_CORNERS = 4;
constexpr uint32_t TRIANGLE_CORNERS = 3;
constexpr uint32_t QUAD_INDEX_COUNT = 6;
constexpr uint16_t QUAD_INDICES[QUAD_INDEX_COUNT] = { 0, 1, 2, 0, 2, 3 };

static uint32_t shapes_circle_segments(float radius);

void shapes_draw_line(RendererState* renderer,
                      RendererPoint from,
                      RendererPoint to,
                      float thickness,
                      RendererColor color)
{
    float dx = to.x - from.x;
    float dy = to.y - from.y;
    float length = sqrtf(dx * dx + dy * dy);
    if (length == 0.0f)
    {
        return;
    }

    // Half the thickness to each side, at a right angle to the line.
    float side_x = -dy / length * thickness * HALF;
    float side_y = dx / length * thickness * HALF;

    RendererVertex corners[QUAD_CORNERS] = {
        { from.x + side_x, from.y + side_y, 0, 0, color },
        { to.x + side_x, to.y + side_y, 0, 0, color },
        { to.x - side_x, to.y - side_y, 0, 0, color },
        { from.x - side_x, from.y - side_y, 0, 0, color },
    };

    renderer_draw_mesh(renderer, RendererTextureHandle{}, corners, QUAD_CORNERS, QUAD_INDICES,
                       QUAD_INDEX_COUNT);
}

void shapes_draw_rect_outline(RendererState* renderer,
                              RendererRect rect,
                              float thickness,
                              RendererColor color)
{
    if (thickness <= 0.0f)
    {
        return;
    }

    // A border thicker than half the rect would overlap itself; then it is just the rect.
    float limit = fminf(rect.width, rect.height) * HALF;
    if (thickness >= limit)
    {
        renderer_draw_rect(renderer, rect, color);
        return;
    }

    float inner_height = rect.height - 2.0f * thickness;
    float right = rect.x + rect.width - thickness;
    float bottom = rect.y + rect.height - thickness;

    renderer_draw_rect(renderer, RendererRect{ rect.x, rect.y, rect.width, thickness }, color);
    renderer_draw_rect(renderer, RendererRect{ rect.x, bottom, rect.width, thickness }, color);
    renderer_draw_rect(renderer, RendererRect{ rect.x, rect.y + thickness, thickness,
                                               inner_height }, color);
    renderer_draw_rect(renderer, RendererRect{ right, rect.y + thickness, thickness,
                                               inner_height }, color);
}

void shapes_draw_circle(RendererState* renderer,
                        RendererPoint center,
                        float radius,
                        RendererColor color)
{
    if (radius <= 0.0f)
    {
        return;
    }

    // A fan of triangles around the center: vertex 0 is the center, then the edge points.
    RendererVertex vertices[CIRCLE_MAX_SEGMENTS + 1];
    uint16_t indices[CIRCLE_MAX_SEGMENTS * TRIANGLE_CORNERS];
    uint32_t segments = shapes_circle_segments(radius);

    // The edge point is turned one segment at a time (2 multiplies) instead of calling sin and
    // cos for every segment.
    float step_cosine = cosf(TWO_PI / (float)segments);
    float step_sine = sinf(TWO_PI / (float)segments);
    float edge_x = 1.0f;
    float edge_y = 0.0f;

    vertices[0] = RendererVertex{ center.x, center.y, 0, 0, color };
    for (uint32_t segment = 0; segment < segments; ++segment)
    {
        vertices[segment + 1] = RendererVertex{ center.x + edge_x * radius,
                                                center.y + edge_y * radius, 0, 0, color };
        float next_x = edge_x * step_cosine - edge_y * step_sine;
        edge_y = edge_x * step_sine + edge_y * step_cosine;
        edge_x = next_x;

        uint16_t* triangle = indices + segment * TRIANGLE_CORNERS;
        triangle[0] = 0;
        triangle[1] = (uint16_t)(segment + 1);
        triangle[2] = (uint16_t)((segment + 1) % segments + 1);
    }

    renderer_draw_mesh(renderer, RendererTextureHandle{}, vertices, segments + 1, indices,
                       segments * TRIANGLE_CORNERS);
}

void shapes_draw_circle_outline(RendererState* renderer,
                                RendererPoint center,
                                float radius,
                                float thickness,
                                RendererColor color)
{
    if (radius <= 0.0f || thickness <= 0.0f)
    {
        return;
    }

    if (thickness >= radius)
    {
        shapes_draw_circle(renderer, center, radius, color);
        return;
    }

    // Pairs of outer and inner edge points, each neighbouring pair joined by a quad.
    RendererVertex vertices[CIRCLE_MAX_SEGMENTS * 2];
    uint16_t indices[CIRCLE_MAX_SEGMENTS * QUAD_INDEX_COUNT];
    uint32_t segments = shapes_circle_segments(radius);
    float inner = radius - thickness;

    float step_cosine = cosf(TWO_PI / (float)segments);
    float step_sine = sinf(TWO_PI / (float)segments);
    float cosine = 1.0f;
    float sine = 0.0f;

    for (uint32_t segment = 0; segment < segments; ++segment)
    {
        vertices[segment * 2] = RendererVertex{ center.x + cosine * radius,
                                                center.y + sine * radius, 0, 0, color };
        vertices[segment * 2 + 1] = RendererVertex{ center.x + cosine * inner,
                                                    center.y + sine * inner, 0, 0, color };
        float next_cosine = cosine * step_cosine - sine * step_sine;
        sine = cosine * step_sine + sine * step_cosine;
        cosine = next_cosine;

        uint16_t outer_here = (uint16_t)(segment * 2);
        uint16_t inner_here = (uint16_t)(outer_here + 1);
        uint16_t outer_next = (uint16_t)(((segment + 1) % segments) * 2);
        uint16_t inner_next = (uint16_t)(outer_next + 1);

        uint16_t* quad = indices + segment * QUAD_INDEX_COUNT;
        quad[0] = outer_here;
        quad[1] = outer_next;
        quad[2] = inner_next;
        quad[3] = outer_here;
        quad[4] = inner_next;
        quad[5] = inner_here;
    }

    renderer_draw_mesh(renderer, RendererTextureHandle{}, vertices, segments * 2, indices,
                       segments * QUAD_INDEX_COUNT);
}

static uint32_t shapes_circle_segments(float radius)
{
    float edge = TWO_PI * radius;
    uint32_t segments = (uint32_t)ceilf(edge / CIRCLE_PIXELS_PER_SEGMENT);
    if (segments < CIRCLE_MIN_SEGMENTS)
    {
        return CIRCLE_MIN_SEGMENTS;
    }

    if (segments > CIRCLE_MAX_SEGMENTS)
    {
        return CIRCLE_MAX_SEGMENTS;
    }

    return segments;
}
