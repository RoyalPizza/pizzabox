# pizzabox

A small 2D game engine in C-style C++, for Windows on Direct3D 11. Game content is data-driven
from TOML files and packed into a single `data.pak`.

## Status

The engine core is built and tested: window, keyboard, mouse and gamepads, a Direct3D 11 sprite
renderer (camera, fixed game resolution, render targets, blend modes, build-time shaders, opt-in
HD art), bitmap text, XAudio2 audio, arena memory, and resource packing. Its sprite speed has been
measured side by side with Godot 4.7.

Still open: whether it stays a generic 2D engine or is built for a top-down monster tamer. Entities
are designed but not built yet. Progress and measurements are in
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

## Testing

```
bin\engine_tests.exe        # must report 0 failed
bin\benchmark.exe           # measure renderer changes before and after
```

## Docs

| Doc | What |
| --- | --- |
| [pizzabox_design_architecture.md](docs/pizzabox_design_architecture.md) | Design principles and architecture |
| [renderer.md](docs/renderer.md) | Renderer decisions |
| [platform.md](docs/platform.md) | Window, input, gamepads and timing |
| [entities.md](docs/entities.md) | Entity design (draft) |
| [pizzabox_tasks.md](docs/pizzabox_tasks.md) | Goals, progress and open decisions |
