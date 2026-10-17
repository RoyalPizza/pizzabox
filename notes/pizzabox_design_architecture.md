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
- **Build Simplicity**: CMake-based builds with backend implementations selected per target.
- **Extensibility**: Platform and renderer use function pointer tables for future backends.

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
- **Fixed Timestep**: 60 FPS update, variable render with interpolation.

## 3. Entry Points & Abstractions
- **Entry Point**: `platform_win32.cpp` -> `WinMain()`
- **Platform Abstraction**: Function table in `platform.h`
- **Renderer Abstraction**: API in `renderer.h`, implemented in `renderer_directx.cpp`

## 4. Detailed Systems

### Platform System
- Window creation, message pump, raw keyboard/mouse input.
- High-resolution timing.

### Renderer System (DirectX 11)
- Minimal quad batch renderer (position + UV + color).
- Texture atlasing support planned.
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
- `toml-c` parser.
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
- Current text slice uses a small 5x7 bitmap font renderer with scale and color.

### Audio System
- Current backend uses XAudio2 behind `audio.h`; miniaudio can replace the backend when that dependency is added.
- Voice pool for simultaneous playback.
- Music + SFX support.

### Logging
- Console + file output with levels.

### Utilities
- glm math, stb_image, stb_truetype.

## 5. Folder Structure
```text
pizzabox/
|-- notes/
|-- source/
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
|-- third-party/
|   `-- tomlc99/
|-- tools/
|-- lib/              # static .lib files
|-- include/          # third-party headers
|-- bin/
|-- CMakeLists.txt
|-- build/            # ignored CMake build tree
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
