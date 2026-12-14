# pizzabox Design & Architecture Document

**Project Name:** pizzabox  
**Type:** Lightweight homebrew top-down 2D monster tamer engine (Coromon-style)  
**Version:** 0.1 MVP  
**Language:** C++20 using a strict C-style subset  
**Target:** Windows first (Win32 + DirectX 11), multi-platform later  
**Philosophy:** Minimal, fully owned, data-driven, bulletproof, easy to debug and extend.

## 1. Core Design Principles
- **Procedural C-style in C++**: All code uses the `Struct_Action(Struct* s, ...)` pattern. No OOP features.
- **Explicit State Passing**: Every function takes its system struct pointer.
- **One Main GameState**: Central hub containing references to all major systems.
- **Data-Driven**: All game content (monsters, moves, maps, etc.) comes from TOML files.
- **No Compression**: Use plain TOML saves and simple asset packing.
- **Memory Discipline**: Custom arena allocator only. No `new`/`malloc` outside it.
- **Build Simplicity**: No build system. `build.bat` (Windows) and later `build.sh` (Linux) call the compiler directly and pick the backend files per platform.
- **Backends**: Platform and renderer are plain free functions declared in `platform.hpp` / `renderer.hpp`. Each backend is its own `.cpp`; the build script picks which one to compile.

## 2. High-Level Architecture
```text
platform_win32.cpp (WinMain entry)
    ->
GameState (contains all systems)
    |-- Platform
    |-- Renderer (DirectX 11)
    |-- Resource Manager
    |-- Memory Arena Allocator
    |-- Scene Manager
    |-- Input + Timer
    |-- Logging
    |-- World (Tilemap, Entities)
    |-- Gameplay (Monster, Battle, etc.)
    |-- Audio
    `-- UI (custom + ImGui for tools)
```

- **Scene Stack**: Overworld, Battle, Menu, etc. with `Scene_Update` / `Scene_Draw`.
- **Two updates**: `game_update` once per frame for most game code, and `game_fixed_update` at a fixed 60 Hz for physics; drawing runs every frame and blends the last two physics steps.

## 3. Entry Points & Abstractions
- **Entry Point**: `platform_win32.cpp` -> `WinMain()`
- **Platform Abstraction**: Free functions in `platform.hpp`, implemented in `platform_win32.cpp`
- **Renderer Abstraction**: API in `renderer.hpp`, implemented in `renderer_directx11.cpp`

## 4. Detailed Systems

### Platform System
- Window creation, message pump, raw keyboard/mouse input (our own Win32 code).
- Gamepads through SDL3 (gamepad part only, prebuilt static library in `lib/`); see `docs/platform.md`.
- High-resolution timing.

### Renderer System (DirectX 11)
- Quad batch renderer (position + UV + color + texture slot). Up to 8 textures per batch; untextured shapes use a 1x1 white texture.
- Texture regions (`renderer_draw_texture_region`) for atlases and sprite sheets.
- Custom pixel shaders from HLSL files in `resources/shaders/`; changing shader or shader parameters starts a new batch.
- Compressed textures (`RendererTextureDescription.format` BC1 / BC3 / BC7, with `mip_levels`): 1/8 or 1/4 the memory of RGBA8, immutable, sizes in multiples of 4, sRGB variants under gamma correction. The renderer only uploads them; compressing art needs an encoder tool (not chosen yet).
- Updatable textures (`RendererTextureDescription.updatable`, `renderer_update_texture`): replace a region of pixels; quads drawn earlier in the frame keep the old pixels. Normal textures stay immutable.
- Shapes (`renderer/shapes.hpp`): lines, rect outlines, filled circles and rings, built on the renderer's public calls (so every backend gets them), for debug views and simple shapes.
- Meshes (`renderer_draw_mesh`): vertices (position, 0-1 texture coordinates, color) and triangle indices, textured or not; for skeletal animation, squash and stretch, ropes, terrain. Each triangle goes through the quad batch, so meshes batch and order with everything else.
- Shader textures (`renderer_set_shader_textures`): up to 4 extra textures a custom shader reads with `sample_shader_texture(index, uv)`: masks, palettes, noise, light maps (render targets work too). A change starts a new batch.
- Shaders are compiled at build time only (`tools/compile_shaders.cpp`, run by `build.bat`): a shader error fails the build with its file and line. The engine's own shaders are built into the exe; game shaders are packed as `.cso` bytecode. The game never compiles HLSL and doesn't need `d3dcompiler_47.dll`. No shader hot reload.
- Sprites (`renderer_draw_sprite`): texture region, tint, flip x/y, rotation (radians, clockwise on screen) around a pivot given as a fraction of the rect (default center).
- Blend modes: ALPHA (default), ADDITIVE, MULTIPLY. MULTIPLY treats see-through pixels as "no change" through a footer the engine adds after every pixel shader. A mode change starts a new batch.
- Render targets (`renderer_create_render_target` / `renderer_set_render_target` / `renderer_clear`): textures the game draws into and then draws like any texture (minimaps, full-screen effects, lighting). Camera and scissor work in the target's pixels. Contents drawn see-through come out premultiplied; draw them with the PREMULTIPLIED_ALPHA blend mode.
- Scissor (`renderer_set_scissor` / `renderer_clear_scissor`): cuts drawing to a rectangle in game pixels (screen space, unaffected by the camera), for scrolling lists and text boxes. A change starts a new batch.
- Units are pixels only, like Godot 2D: no world units or pixels-per-unit. y points down; (0, 0) is the top-left.
- Fixed game resolution (e.g. 640x360): drawn into an offscreen texture and scaled to the window, with black bars. `scale_mode` INTEGER (default: largest whole number, crisp) or FIT (any scale, smoothly filtered, for HD art). 0 means draw at the window size.
- Gamma correction, opt-in (`RendererDescription.gamma_correct`, default off): textures and render targets use sRGB formats (the back buffer through an sRGB view), so blending, filtering and anti-aliasing happen in linear light; vertex and clear colors are converted from sRGB. Opaque colors look the same either way.
- Anti-aliasing, opt-in (`RendererDescription.multisample_count`, default 1 = off): the game draws into a multisampled image that is resolved into the game image each frame; it follows the window when there is no fixed game size. Smooths edges of rotated sprites, triangles and meshes; render targets made by the game aren't anti-aliased.
- Texture filter per texture: PIXEL (default: nearest texel, no extra memory) or SMOOTH (filtered, mipmapped, stored premultiplied so see-through edges don't fringe; sampled back as straight alpha, so drawing, blending and custom shaders work the same). Both kinds batch together.
- Camera (`renderer_set_camera`): x, y is the world pixel at the center of the view, zoom scales it (whole numbers keep pixel art even). `renderer_set_screen_space` for UI. Camera math (world/game conversion, visible rect for culling) is in `renderer/camera.hpp`; culling itself is the game's job.
- Camera (orthographic).

### Memory Allocator
- Simple linear arenas: permanent, frame-temp, level-temp.
- Tagged allocations for tracking (`Arena_Alloc(arena, size, "textures")`).
- Reset capability for temp memory.

### Resource System
- Loose files in development.
- Packed `data.pak` in release.
- Header per asset: type, size, path string.
- Handles (`uint32_t`) for textures, audio, fonts.
- Path-based loading (`textures/player.png`).
- Current texture slice supports ASCII PPM files and packs sample textures with `pack_resources`.

### Data System
- TOML parser: tomlc17, vendored in `third-party/` when the first feature needs it.
- MonsterDB, MoveDB, etc. loaded into structs.

### Game Framework
- Scene management.
- Event/trigger system for overworld.
- Save system (TOML).

### Gameplay Systems
- Monster stats, types, evolutions.
- Turn-based battle state machine.
- Party management, taming mechanics.

### UI Framework
- Lightweight immediate-mode custom UI for in-game.
- Dear ImGui for editor tools only.
- Current text uses a built-in 5x7 bitmap font baked into an atlas texture at startup.

### Audio System
- Current backend uses XAudio2 behind `audio.hpp`; miniaudio can replace the backend when that dependency is added.
- Voice pool for simultaneous playback.
- Music + SFX support.

### Logging
- Console + file output with levels.

### Utilities
- glm math, stb_image, stb_truetype.

## 5. Folder Structure
```text
pizzabox/
|-- docs/
|-- src/
|   |-- platform/
|   |-- renderer/
|   |-- memory/
|   |-- resources/
|   |-- core/
|   |-- world/
|   |-- gameplay/
|   |-- data/
|   |-- audio/
|   |-- ui/
|   |-- utils/
|   `-- main.cpp
|-- resources/
|   |-- textures/
|   |-- audio/
|   |-- fonts/
|   |-- data/
|   `-- maps/
|-- third-party/      # vendored libraries (tomlc17 when needed)
|-- tools/
|-- lib/              # static .lib files
|-- include/          # third-party headers
|-- bin/
|-- obj/              # intermediate .obj files
|-- build.bat
`-- data.pak          # release packed assets
```

## 6. Overall Goals
- Create a focused engine capable of a full Coromon-like experience.
- Stay under ~15k LOC for MVP.
- Prioritize iteration speed and debuggability.
- Support easy porting later.

## 7. Milestones Alignment
See separate `pizzabox_tasks.md` for phased implementation goals.

**Last Updated:** May 2026
