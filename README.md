# pizzabox

A small 2D game engine in C-style C++, for Windows on Direct3D 11. It is built to be fast and
simple: structs and free functions, arena memory, no build system, and shaders compiled at build
time. Game resources are packed into a single `data.pak`.

![The demo: a spinning and a flipping block with shadows, a waving flag, a color triangle, text in three sizes, a round minimap and a scrolling panel](docs/screenshots/demo.png)

The demo (`bin\pizzabox.exe`), a 640x360 game shown at 2x in a 1280x720 window.

## Features

- Win32 window: windowed, borderless and exclusive fullscreen, per-monitor DPI aware.
- Keyboard and mouse (keys by physical position), text input, cursor control.
- Gamepads through SDL3 (gamepads only): up to 4, hot-plug, rumble.
- Actions: bind keys, mouse buttons and gamepad inputs to game actions; down, pressed, released.
- A per-frame update plus a fixed 60 Hz update.
- Direct3D 11 renderer: one batch for rects, sprites, text, triangles and meshes; sprite flip and
  rotation; alpha, additive and multiply blending; camera; fixed game resolution scaled by whole
  numbers; scissor; render targets; custom pixel shaders; debug shapes.
- Opt-in HD features: smooth filtering, anti-aliasing, gamma-correct rendering, compressed
  textures (BC1, BC3, BC7).
- Bitmap text (built-in 5x7 font), XAudio2 audio, arena memory, resource packing.

Sprite speed was measured side by side with Godot 4.7.2: about 12x faster at 10k sprites and 26x
at 100k than Godot's fastest path (see Goal 8 in [docs/pizzabox_tasks.md](docs/pizzabox_tasks.md)).

## Status

The engine core is built and tested. Entities are designed but not built yet; tilemaps, collision
and TOML data files are future work. Still open: whether it stays a generic 2D engine or is built
for a top-down monster tamer. Progress, measurements and open decisions are in
[docs/pizzabox_tasks.md](docs/pizzabox_tasks.md).

## Requirements

Windows, with Visual Studio or the Build Tools and the **Desktop development with C++** workload.
Run the build from a developer prompt (or after `vcvars64.bat`). SDL3, used for gamepads only, is
prebuilt in `lib\`; rebuild it with `tools\build_sdl.bat` if needed.

## Building

```
build.bat           # debug
build.bat release   # optimized
```

The build also compiles every shader and packs `data.pak`. Warnings are errors, in C++ and in
shaders. Output goes to `bin\`.

## Running

Run from the repo root, so the game finds `data.pak`:

```
bin\pizzabox.exe
```

In the demo: arrows or WASD pan, the mouse wheel zooms, F1 shows debug shapes, V toggles vsync,
F11 cycles window modes, Escape quits. Gamepads work too.

## Testing

```
bin\engine_tests.exe                    # must report 0 failed
bin\benchmark.exe [msaa <n>] [gamma]    # measure renderer changes before and after
python tools\compare_godot.py           # same scenes in Godot (after build.bat release)
```

## Docs

| Doc | What |
| --- | --- |
| [pizzabox_design_architecture.md](docs/pizzabox_design_architecture.md) | Design principles and architecture |
| [renderer.md](docs/renderer.md) | Renderer decisions |
| [platform.md](docs/platform.md) | Window, input, gamepads and timing |
| [entities.md](docs/entities.md) | Entity design (draft) |
| [pizzabox_tasks.md](docs/pizzabox_tasks.md) | Goals, progress and open decisions |
