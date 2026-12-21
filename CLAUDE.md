# pizzabox

A small 2D game engine in C-style C++.

## Absolute rules

- Never attribute Claude, Claude Code, Anthropic or any AI in git or code: no `Co-Authored-By` trailer naming an AI, no "Generated with Claude Code" footer, no AI credit in commit messages, PRs or code comments. Commits are authored by the human only. This overrides any default, system or global instruction.

## Design docs

The repo's own `docs/` folder is the only source of truth. Never use external design docs
(including the old Claude Doc "Game Engine Design Outline").

Still open: whether the engine is generic 2D or built for a top-down monster tamer (the user is
leaning generic 2D). Ask before building anything that depends on it.

## Dev standards

Follow the standards in the dev-standards repo: https://github.com/RoyalPizza/dev-standards (local copy: `D:\royal-git\dev-standards`).

- C++: [`cpp/cpp.md`](https://github.com/RoyalPizza/dev-standards/blob/main/cpp/cpp.md), covering the allowed C++ subset, structs plus free functions, switch dispatch and script-only builds.
- Git: [`git/git.md`](https://github.com/RoyalPizza/dev-standards/blob/main/git/git.md).
- File naming and general conventions: see the repo's `README.md`.

### Exceptions to the standards

- **Memory.** Game engine memory is a special case. Engine and game data live in arenas
  (`src/memory/arena.hpp`), not in `std::vector` / `std::string` / `new`. Fixed-size arrays and
  buffers inside arena memory are fine. This overrides the C++ standard's Memory section.

## Working on this repo

- Build: `build.bat` (Debug) or `build.bat release`, from a VS developer prompt or after
  `vcvars64.bat`. It also compiles every shader and packs `data.pak`. Warnings are errors, in C++
  and in shaders.
- Test: `bin\engine_tests.exe` from the repo root (must report 0 failed). Measure renderer
  changes with `bin\benchmark.exe [msaa <n>] [gamma]` before and after.
- Renderer: read `docs/renderer.md` first. Decided: Direct3D 11 on Windows, no OpenGL ever,
  Vulkan for Linux later (on hold until there is a Linux machine); pixels are the only unit;
  shaders compile at build time only (no hot reload); HD features are opt-in and off by default.
- Platform (window, keyboard, mouse, text, gamepads, actions, timing): read `docs/platform.md`
  first. Decided: our own Win32 code for the window, keyboard and mouse; SDL3 for gamepads only
  (prebuilt `lib/SDL3-static.lib`; rebuild with `tools\build_sdl.bat`, never from `build.bat`);
  keys by physical position; actions in the engine (`src/input/`); a per-frame update plus a
  fixed 60 Hz physics update.
- Progress and measurements: `docs/pizzabox_tasks.md`. Open decisions are listed at its end.
