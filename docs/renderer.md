# pizzabox renderer

How the renderer works and how to use it. Read this before changing or using the renderer. The API
reference is the comment above every call in `src/renderer/renderer.hpp`; this doc is the part
the comments can't hold: how the pieces fit, what costs what, and the rules that keep it fast.

Files:

| File | What it is |
| --- | --- |
| `src/renderer/renderer.hpp` | The whole public API. Backend-independent. |
| `src/renderer/renderer_directx11.cpp` | The only backend: Direct3D 11 on Windows. |
| `src/renderer/shader_source.hpp` | The HLSL header and footer every shader is built from. |
| `src/renderer/camera.hpp` | Camera math: world/game pixel conversion, visible rect. |
| `src/renderer/shapes.hpp` | Lines, rect outlines, circles, rings (built on the public API). |
| `tools/compile_shaders.cpp` | Compiles every shader at build time. |
| `tools/engine_tests.cpp` | Engine tests; most renderer tests read pixels back. |
| `tools/benchmark.cpp` | Stress benchmark. |

## Decisions

- **Windows: Direct3D 11 only.** No OpenGL, on Windows or anywhere. Linux will get a Vulkan
  backend (`renderer_vulkan.cpp`), on hold until there is a Linux machine. Keep `renderer.hpp`
  free of anything Direct3D-specific.
- **Pixels are the only unit**, like Godot 2D: no world units, no pixels-per-unit. y points
  down, (0, 0) is the top-left.
- **Shaders compile at build time only.** The game never compiles HLSL and doesn't ship
  `d3dcompiler_47.dll`. A shader error fails `build.bat`. No shader hot reload.
- **Pixel art is the default; HD art is opt-in.** Every HD feature (SMOOTH textures, FIT scaling,
  anti-aliasing, gamma correction, compressed textures) is off unless asked for, and off it
  changes nothing.
- **Everything is one quad batcher.** Rects, sprites, text, triangles, meshes and shapes all
  become quads in one batch, drawn in the order they were recorded.

## Frame

```cpp
renderer_wait_for_frame(&renderer);   // top of the loop, before reading input
platform_poll_events(&platform);
// ... update the game ...
renderer_begin_frame(&renderer, clear_color);
// ... draw ...
renderer_end_frame(&renderer);        // draws what's left, scales the game image, presents
```

- `renderer_wait_for_frame` blocks until the swap chain can take a frame (frame latency 2), so
  input is read as late as possible. It returns at once if nothing was presented since the last
  wait (a minimized window).
- Call `renderer_resize` when the window size changes (0 x 0 means minimized: skip drawing).
- `renderer_is_device_lost` turns true after a driver crash or update, or a failure the renderer
  can't recover from (the GPU refusing a new window size); nothing draws after that, every call
  is safe, and the game should quit.
- A covered (occluded) window shows nothing: the loop sleeps ~16 ms a frame instead of drawing.
- `renderer_set_exclusive_fullscreen` goes with the platform's EXCLUSIVE_FULLSCREEN window mode;
  the swap chain takes the display at `begin_frame` while the window is in front (see
  `docs/platform.md`). No tearing flag is used while in it. Direct3D 11 refuses exclusive
  fullscreen to a swap chain with a waitable object, so while it is wanted the swap chain is made
  again without one (Present then does the waiting, still at frame latency 2), and with one again
  after. A fullscreen change while minimized (alt-tab) resizes the back buffers once the window
  has a size again; frames aren't presented until then.
- **Two-GPU laptops.** The renderer picks the fast GPU, but the screen is often wired to the
  built-in one, and the NVIDIA or AMD driver gives the fast GPU the screen only to programs that
  ask (or that it recognizes). The renderer exports `NvOptimusEnablement` and
  `AmdPowerXpressRequestHighPerformance` to ask; without them frames go through a copy to the
  other GPU and exclusive fullscreen is refused (`DXGI_ERROR_UNSUPPORTED`). Linking the exports
  makes the linker write a `.lib` and `.exp` beside each exe in `bin/`; they aren't needed.
- The full loop, with input and the two game updates, is in `docs/platform.md`.

## Coordinates, game resolution, camera

- **Game resolution**: `RendererDescription.game_width/height`, e.g. 320 x 180 or 640 x 360. The
  game draws into an offscreen image of that size, which `end_frame` scales into the window with
  black bars. `scale_mode` INTEGER (default) scales by the largest whole number that fits
  (crisp pixel art); FIT scales by any amount, smoothly (HD art). 0 x 0 draws at the window size.
- **Screen space** (every frame starts here): (0, 0) is the top-left game pixel. Use it for UI.
- **Camera**: `renderer_set_camera({ x, y, zoom })`. x, y is the world pixel at the center of
  the view; zoom 2 shows each world pixel as 2 x 2 game pixels (whole numbers keep pixel art
  even). `renderer_set_screen_space()` goes back.
- **Mouse to world**: `renderer_window_to_game(mouse)` undoes the scaling and bars, then
  `camera_game_to_world(camera, game_width, game_height, point)`.
- **Culling** is the game's job: `camera_get_view` gives the visible world rect,
  `camera_is_visible` tests a rect against it.

## Drawing

| Call | Draws |
| --- | --- |
| `renderer_draw_rect` | A filled rectangle. |
| `renderer_draw_texture` | A whole texture stretched over a rect (the fastest textured draw). |
| `renderer_draw_texture_region` | Part of a texture (atlas, sprite sheet), tinted. |
| `renderer_draw_sprite` | A `RendererSprite`: region, tint, `flip_x`/`flip_y`, rotation (radians, clockwise on screen) around `pivot` (a fraction of the rect, default center). |
| `renderer_draw_triangle` | One triangle with a color per corner. |
| `renderer_draw_mesh` | Indexed triangles with per-vertex position, 0-1 texture coordinates and color. For skeletal animation, squash and stretch, ropes, terrain. Texture 0 = untextured. |
| `font_draw_text` (ui/font.hpp) | Text in the built-in 5 x 7 font, one quad per character. |
| `shapes_draw_*` (renderer/shapes.hpp) | Lines, rect outlines, filled circles, rings. |

Every draw is recorded into the batch; nothing reaches the GPU until the batch is flushed.
Draw order is recording order: there are no layers or depth. Sort before drawing if you need it
(that belongs to the game or world layer, not the renderer).

## Batching: what starts a new draw call

The batch holds up to 16384 quads and 8 different textures. It is drawn (one `DrawIndexed`)
when it is full, when a 9th texture is needed, at `end_frame`, or when any of this state
**changes**:

| State | Call | Every frame starts with |
| --- | --- | --- |
| Shader | `renderer_set_shader` | the default shader |
| Shader parameters | `renderer_set_shader_parameters` | all zeros |
| Shader textures | `renderer_set_shader_textures` | none |
| Blend mode | `renderer_set_blend_mode` | ALPHA |
| Scissor | `renderer_set_scissor` / `renderer_clear_scissor` | none |
| Camera / screen space | `renderer_set_camera` / `renderer_set_screen_space` | screen space |
| Render target | `renderer_set_render_target` | the game image |

Setting the same value again costs nothing. Changing it costs one draw call. Mixing rects,
sprites, text and meshes does **not** split batches, and neither does using up to 8 textures.

To keep draw calls low: group draws by shader, blend mode and target; put art for one scene in
few textures (atlases); don't flip state back and forth inside a loop.

## Textures

`renderer_create_texture(description)` returns a handle; `renderer_destroy_texture` frees it.
Handles carry a generation, so a handle to a destroyed texture draws nothing even after its slot
is reused (23 bits: a slot that would wrap is retired, never reused). Up to 256 textures
(including render targets) at once. The renderer's own textures (the white texture, the game
image) can't be destroyed or drawn into with a guessed handle, and the game image can't be drawn
into itself.

`RendererTextureDescription`:

| Field | Values |
| --- | --- |
| `pixels` | RGBA8: width x height x 4 bytes, rows top to bottom. Compressed: blocks of every mip level, largest first. |
| `filter` | PIXEL (default): nearest texel, no extra memory. SMOOTH: filtered, mipmapped, a third more memory. |
| `format` | RGBA8 (default), BC1 (1/8 the memory, opaque or on/off alpha), BC3 (1/4, smooth alpha), BC7 (1/4, best quality). |
| `mip_levels` | Compressed only: how many levels `pixels` holds (the GPU can't make them for compressed formats). |
| `pixels_size` | Compressed only: the bytes in `pixels`; must be exactly what size, format and levels need, or the texture is refused. |
| `updatable` | Allow `renderer_update_texture` later (generated maps, paint canvases). Not for compressed. |

- **SMOOTH** textures are stored premultiplied (so see-through edges don't get light or dark
  fringes) and the shader turns them back into straight alpha, so everything else treats PIXEL
  and SMOOTH alike. Both kinds batch together.
- **Compressed** textures need sizes in multiples of 4, are immutable, and (if SMOOTH) must
  arrive premultiplied. The renderer only uploads them: an encoder tool to make BC7 from art is
  not chosen yet.
- **`renderer_update_texture`**: quads drawn earlier in the frame still show the old pixels (the
  batch is drawn first if it uses the texture).

## Render targets

`renderer_create_render_target(width, height)` gives a texture handle the game can draw into
(`renderer_set_render_target`) and draw like any texture: minimaps, full-screen effects,
lighting. `renderer_clear(color)` fills the current target. Targets keep their contents until
cleared; camera and scissor work in the target's pixels; a target can't be drawn into itself
(skipped with a warning).

Where see-through things were drawn into a transparent target, its colors are premultiplied:
draw that target with the **PREMULTIPLIED_ALPHA** blend mode, or half-transparent pixels come out
too dark.

## Blend modes

| Mode | Use |
| --- | --- |
| ALPHA (default) | Normal see-through drawing. |
| ADDITIVE | Glows, fire, light, particles. |
| MULTIPLY | Shadows, tints. See-through pixels change nothing (the shader footer handles it). |
| PREMULTIPLIED_ALPHA | Drawing render targets that hold see-through drawing. |

## Scissor

`renderer_set_scissor(rect)` cuts everything outside a rectangle (in the current target's
pixels, unaffected by the camera): scrolling lists, text boxes. `renderer_clear_scissor()`
lifts it. For other shapes use a mask (next section).

## Shaders

A shader is an `.hlsl` file in `resources/shaders/` that writes one function:

```hlsl
float4 ps_main(PsIn input) : SV_TARGET
{
    float4 color = sample_slot(input.texture_slot, input.uv) * input.color;  // the default
    color.a *= sample_shader_texture(0, input.uv).a;                         // e.g. a mask
    return color;
}
```

The engine puts its header in front (`shader_source.hpp`), which gives you:

| Name | What |
| --- | --- |
| `PsIn` | `position`, `uv`, `color` (vertex color), `texture_slot` |
| `sample_slot(slot, uv)` | The quad's own texture, PIXEL or SMOOTH, straight alpha. |
| `sample_shader_texture(index, uv)` | Extra texture 0-3 from `renderer_set_shader_textures`. |
| `parameters[4]` | 16 floats from `renderer_set_shader_parameters` (e.g. time in `parameters[0].x`). |
| `screen_size` | The current target's size in pixels. |

- `build.bat` compiles every `resources/shaders/*.hlsl` to a `.cso` beside it (and packs it).
  Errors and warnings fail the build with the file and line. Load with
  `resource_manager_load_shader("resources/shaders/name.cso")`.
- The engine wraps your `ps_main` (the real entry point is `pizzabox_pixel`): don't write your
  own entry point or declare `SV_TARGET` elsewhere.
- Up to 64 shaders. A bad or destroyed shader handle draws with the default shader.

## Opt-in features (`RendererDescription`)

| Field | Default | Effect | Cost |
| --- | --- | --- | --- |
| `scale_mode` | INTEGER | FIT: any-scale, smooth scaling of the game image. | None measurable. |
| `multisample_count` | 1 (off) | 2/4/8: anti-aliased edges on rotated sprites, triangles, meshes. Only the game image; falls back to off if unsupported. | 4x: up to ~0.6 ms GPU at 100k rotated sprites. |
| `gamma_correct` | false | Blends, filters and anti-aliases in linear light (glows and soft edges as bright as they should be). Colors are still given in sRGB. | None measurable. |
| `vsync` | as given | `renderer_set_vsync` changes it at runtime. | - |

## Limits

| Limit | Value |
| --- | --- |
| Textures (including render targets and the game image) | 256 |
| Shaders (including the default) | 64 |
| Different textures per draw call | 8 |
| Shader textures | 4 |
| Shader parameters | 16 floats |
| Quads per draw call | 16384 |
| Mesh vertices per call | 65536 (16-bit indices) |
| Texture size | 16384 x 16384 (Direct3D 11) |
| Frame latency | 2 frames |

## Performance

Measured with `bin/benchmark.exe` (Release, vsync off, RTX 4060 laptop, 2026-12-14). 99th
percentile frame time in ms; it was within a few tenths across default, 4x MSAA, gamma and both.

| Scene | Frame (p99) |
| --- | --- |
| 10k sprites or rects | 0.4 |
| 100k sprites or rects | 1.3-1.8 |
| 100k rotated + flipped sprites | 2.4-3.1 |
| 20k text characters | 0.5-0.6 |
| 100k-triangle moving mesh | 1.7-1.8 |
| 10k circles (120k triangles) | 2.0-2.7 |
| 50k lines | 2.2-2.5 |
| 100 render target switches | 0.6-0.75 |
| Game-like frame (82 x 47 tiles, 1000 sprites, minimap, shapes, text, camera) | 0.47-0.85 |

CPU cost per quad: ~5 ns plain, ~20 ns rotated (sin/cos). Against Godot 4.7.2 on the same
scenes (`python tools/compare_godot.py`, 2026-12-14, screen on): against Godot's fastest path
(MultiMesh) 5.5-5.7x faster at 10k sprites or rects and 19-20x at 100k; against its other paths
7-40x, up to 137x. The 10k gap is smaller than earlier runs showed because presenting to a live
screen puts a ~0.5 ms floor under every frame (see below).

Rules that keep it fast (each was a real bug or regression):

- **Never read mapped vertex memory.** `directx11_reserve_quad` returns pointers into
  write-combined GPU memory: write every field, never read one back (`corners[3] = corners[2]`
  made meshes 50x slower).
- Keep the plain `renderer_draw_texture` path written out; routing it through another public
  call once cost 50% when inlining changed.
- State changes are the main cost after quad count: see Batching.
- Measure with the benchmark before and after any renderer change, and look at `cpu` (recording)
  and `gpu` separately.
- This laptop's GPU sometimes stalls ~0.5 s when load jumps; Godot sees it too. It inflates
  averages, so compare p99s.
- Small scenes measure the screen, not the renderer: with the screen on and showing the window,
  presenting puts a floor of ~0.5 ms average and ~2 ms p99 under every frame (measured
  2026-12-14, the same before and after the two-GPU exports). The table above was measured
  without that floor; compare `cpu` and `gpu`, and compare runs made with the screen in the same
  state.

## Testing

- `bin/engine_tests.exe` (all engine checks), run from the repo root after `build.bat`. Renderer
  tests draw into a hidden 64 x 64 window and read pixels back with `renderer_capture_frame`; one
  shows the window and reads what it really shows (`PrintWindow`), so a blank window fails. Exits
  non-zero on failure. Expected error lines are announced by an `[info]` line first.
- **Misuse tests**: stale handles past 65536 reuses, guessed handles of the renderer's own
  textures, overflowing update regions, values that aren't blend modes, NaN, compressed data of
  the wrong size, a window size the GPU refuses (the renderer stops cleanly, every call stays
  safe).
- **Chaos tests**: 240 frames of random valid calls (every draw kind, state, target, shader,
  update, destroy and remake, resize), on a plain renderer and on one with every opt-in feature;
  nothing may log a problem, which in Debug includes every Direct3D debug-layer message.
- **Leak tests**: 40 renderer restarts in every mode with big textures and targets left for
  shutdown; memory, handles and GPU memory must stay put (driver memory moves by ~20 MB on its
  own, so the test looks twice).
- `engine_tests chaos N`: only the chaos test, with N seeds (both setups each); run it in Debug,
  where the Direct3D debug layer checks every call.
- `engine_tests fuzz N`: only the parser fuzzer, N rounds. Build `engine_tests` with
  `/fsanitize=address` for long runs (500,000 rounds were clean on 2026-12-14); run it with
  `ASAN_OPTIONS=allocator_may_return_null=1`, since a test asks for an impossible arena.
- `bin/benchmark.exe [msaa <samples>] [gamma]`: every stress case, one line each.
- `python tools/compare_godot.py`: the same scenes in pizzabox and an exported Godot build.
- In Debug builds the D3D debug layer's messages go to the log; a clean run logs none (except the
  one a test causes on purpose with bad shader bytecode).
- `renderer_capture_frame` also works for screenshots from the game.
