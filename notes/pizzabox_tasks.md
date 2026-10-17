# pizzabox Implementation Tasks

**Strict Rules**:
- C++20 files, but use a pure C-style programming model: structs plus free functions.
- Use arenas for all allocations.
- Build with CMake.
- Third-party libraries are linked as static `.lib` files.

## Goal 1: Hello World Game Loop + RGB Triangle
**Status:** Coded and builds on Windows.

- Set up full folder structure.
- Add CMake build configuration for MSVC.
- Implement logging system.
- Implement platform layer with Win32 window + input through `platform.h`.
- Implement renderer layer with DirectX 11 and a basic triangle through `renderer.h`.
- Implement GameState + main loop.
- **End Result**: Rotating RGB triangle in a window.

## Goal 2: Memory Allocator
**Status:** Coded and builds on Windows.

- Implement simple tagged arena allocator.
- Support multiple arenas: permanent, frame, level.
- Integrate arenas into GameState.
- All future systems use arena memory.
- **No visual result**: focus on infrastructure.

## Goal 3: Resource System + Packing
**Status:** Coded and builds on Windows.

- ResourceManager with loose + packed modes.
- Simple `.pak` format with header: type, size, path, data.
- Texture loading for ASCII PPM files.
- Packer tool builds `data.pak` from sample textures.
- **End Result**: Scene with 3 packed textures rendered.

## Goal 4: Simple Text Rendering
**Status:** Coded and builds on Windows.

- Bitmap font atlas approach.
- Font system using resource textures.
- Draw text with scaling and color.
- **End Result**: `HELLO WORLD` in multiple sizes/colors.

## Goal 5: Audio System
**Status:** Coded and builds on Windows.

- Extend Resource System for audio files.
- AudioManager backend currently uses XAudio2; keep it isolated behind `audio.h` so miniaudio can replace it when added.
- Voice pool for concurrent sounds.
- **End Result**: Looping background music + periodic random sound effects.

## Future Goals
- Tilemap + collision
- Overworld movement + encounters
- Battle system
- Monster database (TOML)
- Save system
- Editor tools with ImGui

**Next Action**: Run `bin/pizzabox.exe` and visually/audio verify triangle, packed textures, text, looping music, and periodic SFX.
