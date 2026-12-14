#pragma once

#include "renderer/renderer.hpp"

// Lines, outlines and circles, for debug views (collision boxes, paths, ranges) and simple game
// shapes. Built on renderer_draw_rect and renderer_draw_mesh, so they batch with everything else
// and follow the camera, blend mode, shader, scissor and render target.

// Draws a line thickness pixels wide, centered on the segment. Draws nothing if from and to are
// the same point. (Sizes of 0 or less draw nothing in all of these.)
void shapes_draw_line(RendererState* renderer,
                      RendererPoint from,
                      RendererPoint to,
                      float thickness,
                      RendererColor color);

// Draws the border of rect, thickness pixels wide, inside the rect.
void shapes_draw_rect_outline(RendererState* renderer,
                              RendererRect rect,
                              float thickness,
                              RendererColor color);

// Draws a filled circle. Bigger circles get more segments.
void shapes_draw_circle(RendererState* renderer,
                        RendererPoint center,
                        float radius,
                        RendererColor color);

// Draws a ring thickness pixels wide, inside radius.
void shapes_draw_circle_outline(RendererState* renderer,
                                RendererPoint center,
                                float radius,
                                float thickness,
                                RendererColor color);
