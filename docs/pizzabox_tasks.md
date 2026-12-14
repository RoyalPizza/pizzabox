# pizzabox Implementation Tasks

**Strict Rules**:
- C++20 files, but use a pure C-style programming model: structs plus free functions.
- Use arenas for all allocations.
- Build with `build.bat` (MSVC `cl` called directly); no build system.
- Third-party libraries are linked as static `.lib` files.

## Goal 1: Hello World Game Loop + RGB Triangle
**Status:** Coded and builds on Windows.

- Set up full folder structure.
- Add build configuration for MSVC.
- Implement logging system.
- Implement platform layer with Win32 window + input through `platform.hpp`.
- Implement renderer layer with DirectX 11 and a basic triangle through `renderer.hpp`.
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
- AudioManager backend currently uses XAudio2; keep it isolated behind `audio.hpp` so miniaudio can replace it when added.
- Voice pool for concurrent sounds.
- **End Result**: Looping background music + periodic random sound effects.

## Goal 6: Replace CMake With Build Scripts
**Status:** Done. `build.bat` builds Debug and Release; CMake removed. Repo moved to the dev-standards layout (`src/`, `.hpp`, `docs/`, `#pragma once`, root-relative includes). `build.sh` for Linux comes later.

- Remove `CMakeLists.txt` and the `build/` folder; follow the dev-standards "Building" rules (no build system, plain scripts calling the compiler).
- Add `build.bat` in the project root that calls MSVC `cl` directly: objects to `obj/`, output to `bin/`, Debug by default, `release` as the first argument for an optimized build, C++20, `/W4 /WX`.
- Compile vendored `tomlc99` separately with warnings off (`/W0`), and include its headers as external (`/external:I` + `/external:W0`).
- Build the tools (`pack_resources`, `generate_audio_assets`) from the script, then generate the audio assets and pack `data.pak`, as the CMake custom commands do now.
- Link the same libraries: `user32 gdi32 ole32 d3d11 dxgi d3dcompiler xaudio2`.
- Update `pizzabox.10x` build/rebuild commands to call `build.bat`, with the Visual Studio environment enabled so `cl` is on the PATH.
- Update the "Build with CMake" rule at the top of this file and the CMake mention in `docs/pizzabox_design_architecture.md`.
- **End Result**: `build.bat` produces the same `bin/pizzabox.exe` and `data.pak` as the CMake build, with no CMake in the repo.

## Goal 7: Renderer Performance
**Status:** Done. Measured with `bin/benchmark.exe` (Release, vsync off, RTX 4060 laptop).

- Quad batcher: every draw writes 4 vertices straight into a mapped GPU ring buffer; one `DrawIndexed` per batch of up to 16384 quads and 8 textures. Rects, sprites, text and triangles share one shader and one batch.
- Font atlas: one quad per character instead of one per font pixel. Full 5x7 set (space to `_`).
- Picks the high-performance GPU on laptops with two GPUs (it was using the integrated one).
- Flip-model swap chain with tearing when vsync is off; waitable swap chain with frame latency 2.
- Window resize and minimize handled; the loop sleeps while minimized.
- Fixed 60 Hz game step with interpolation; on-screen FPS / quads / draws line.
- D3D debug layer messages go to the log in Debug builds.
- Release builds use `/GL` + `/LTCG`.
- GPU frame time (timestamp queries) on the stats line and in the benchmark.
- The window stays hidden until the first frame is drawn. Startup is about 0.7-2.3 s, almost all of it the laptop's NVIDIA GPU waking up (0.6-1.7 s) and XAudio2 starting (0.1-0.6 s); shaders compile in 5 ms.
- Platform: per-monitor DPI aware (no blurry stretching on scaled displays); raw keyboard and mouse state (`platform_is_key_down`, `platform_is_mouse_button_down`, mouse position and wheel). Pressed/released and action mapping belong to the game layer and are not built yet.
- Demo: Escape quits, V toggles vsync.
- `renderer_destroy_texture`: freed slots are reused; handles carry a generation so a stale handle draws nothing.
- Fixed: arena allocations were aligned by offset, not address, so alignments above malloc's 16 bytes were wrong.
- `bin/engine_tests.exe`: texture and shader lifetime, shader output read back pixel by pixel, batching, font measuring and arena checks; every shipped shader must compile. Exits non-zero on failure.
- Custom pixel shaders: HLSL files (`resources/shaders/*.hlsl`, packed as `SHADER`) that only write `ps_main`; the engine header gives `PsIn`, `sample_slot`, `parameters[4]` and `screen_size`. `renderer_create_shader` / `set_shader` / `set_shader_parameters` / `destroy_shader`; a shader change splits the batch (1000 switches a frame cost ~0.16 ms). Compile errors are logged with the shader's own file and line; a bad shader falls back to the default.
- `renderer_capture_frame` reads the frame back (screenshots, tests).
- Fixed after review: device loss is reported (`renderer_is_device_lost`) and the demo quits instead of hanging; Alt/F10 no longer open the window menu; left/right Shift/Ctrl/Alt; first frame no longer catches up on startup time; GPU timer read order; one log line per failed map instead of one per quad; feature level 11_0 required (the shaders are SM 5.0).
- Known: on this laptop (locked screen, hybrid GPU) the GPU occasionally stalls ~0.5 s, usually when load jumps. It happens inside the driver, not the engine.

| Scene | Before | After |
| --- | --- | --- |
| rects 10k | 7.49 ms | 0.31 ms |
| rects 100k | 72.3 ms | 0.94 ms |
| sprites 100k | 87.2 ms | 0.94 ms |
| text 20k chars | 198.8 ms | 0.33 ms |

## Goal 25: Exclusive Fullscreen Never Worked
**Status:** Done (2026-12-14). Found by testing with the screen unlocked; details in
`docs/renderer.md` (frame loop and two-GPU laptops).

- Asking for exclusive fullscreen always failed quietly, and the game stayed in a borderless
  window. Two causes. Direct3D 11 refuses exclusive fullscreen to a swap chain with a waitable
  object (`DXGI_ERROR_INVALID_CALL`), so the swap chain is now made again without one while
  exclusive is wanted. And on this two-GPU laptop the screen belongs to the Intel GPU unless the program
  asks NVIDIA for it (`DXGI_ERROR_UNSUPPORTED`), so the exe now exports
  `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance`.
- Alt-tab out of exclusive fullscreen then logged a Present error every frame while minimized
  (DXGI wants the back buffers resized first, and a minimized window has no size). The resize
  now waits for the window to have a size, and nothing is presented until then.
- Tests (376 checks): exclusive fullscreen is really taken, given back when minimized, taken
  again and left, logging nothing; the exe has both exports. The test was checked against the
  old code (it fails). Skipped when the window can't come to the front (locked screen).
- Test fixes: the renderer leak test warms up 20 restarts instead of 3 (with the exports, the
  NVIDIA driver adds ~30 handles over the first ~20 restarts, then stays flat for 200 more:
  measured; 500 plain restarts are flat at 307 handles). The focus test compares the mouse with
  where it was just before, since someone using the mouse can add a real move.
- Measured with the screen unlocked: vsync frame pacing is exact (8.33 ms at 120 Hz in windowed,
  borderless and exclusive, p99 under 9 ms, no missed frames). The demo: F11 twice gives exclusive
  fullscreen, alt-tab minimizes and returning takes it again, Escape quits with code 0.
- Benchmark: small scenes now show a ~2 ms p99 floor from presenting to a live screen; the
  last commit measured the same, so it isn't this change (see `docs/renderer.md`, Performance).
- Checked: Debug and Release (Release run 3 times), 200 chaos seeds in Debug, the suite under
  AddressSanitizer.
- Godot comparison rerun with the screen on: still 5.5-5.7x faster than Godot's fastest path
  (MultiMesh) at 10k sprites or rects, 19-20x at 100k (the Goal 8 table was measured without the
  present floor).

## Goal 24: Overnight Testing Of Platform, Renderer And What They Use
**Status:** Done (2026-12-14, overnight). 153 checks at the start of Goal 23, 369 now.

How it was tested: three independent code reviews (renderer; platform and input; arena,
resources and parsers), a fourth on the night's own fixes, AddressSanitizer builds of the tests,
the benchmark and the game, MSVC static analysis (`/analyze`), randomized chaos and storm tests,
leak tests, a 500,000-round parser fuzz, 1000-seed chaos runs in Debug with the Direct3D debug
layer, and 15- and 5-minute soaks of the real game (Release, and AddressSanitizer) under random
posted input, with the window's pixels read back. A fifth review went through the tests
themselves: 17 checks that could not fail (frame-start resets tested after frames already in
the default state, refusals passing for another reason, pixel checks an empty frame passed)
were made to fail when the behavior breaks, and the untested behavior it listed got tests
(arena marks, shader loading, a full texture table, timing, wheel totals, closing the window,
vsync, GPU timings). Every fix was also checked by running its new test against the old code.

Bugs found and fixed (each with a test that fails without the fix):

- **Arena**: a huge size wrapped the bounds check and `memset` ran off the block; bad
  alignments were only asserted (Release gave wrong pointers); a failed `arena_init` left a
  capacity with no memory. Added `arena_get_mark` / `arena_rewind`.
- **Resources**: a pack entry's size was never checked against the file; a broken pack or PPM
  used up the permanent arena for good; PPM numbers could overflow, values above maxval were
  taken, sizes weren't capped; loose textures and shaders stayed in the arena after the GPU had
  them; a path too long to cache leaked a texture on every load; files over 2 GB broke (32-bit
  `ftell`). The pack tool now writes beside the pack and replaces it only when every file was
  written, refuses `\` paths and matches extensions in any case.
- **WAV**: formats XAudio2 can't play were accepted, and a refused sound was left half-filled.
- **Audio**: with every voice busy, the cut-off sound played on to its end and the new sound
  waited behind it (`FlushSourceBuffers` keeps the playing buffer); busy voices are now
  destroyed.
- **Renderer**: a failed resize or game-image rebuild left null views (crash); an overflowing
  `renderer_update_texture` region could hang the game; out-of-range blend modes read past an
  array; guessed handles could destroy or draw from the renderer's own textures; 16-bit handle
  generations wrapped (now 23 bits, and a slot that would wrap is retired); occluded presents
  stalled the next wait for a second; buffers weren't resized when Windows changed the
  fullscreen state; compressed textures could be read past their data (now `pixels_size`);
  NaN scissors and colors were undefined. Added `font_shutdown`.
- **Platform**: values past the key, button, axis and mode lists were used as indexes; leaving
  exclusive fullscreen came after the window restore (DXGI then put its own window back); huge
  or NaN rumble values were undefined; a failed `platform_init` left the window class
  registered, and a title over 255 characters failed it; overflowing typed text kept later
  characters; a size or mode set while minimized was lost or un-minimized the window, and a
  maximized window came back normal-sized.
- **A regression of the night's own**: the renderer fix that stops the game image being drawn
  into itself also blocked the end-of-frame copy into the window, so games with a fixed game
  size showed a black window. It was on `main` for about an hour (`cf0c28b` to `58513df`); the
  chaos test caught it, and a new test now reads the window's real pixels.

Found, not fixed (outside the engine): SDL 3.4.22 leaks one handle per start and stop of its
joystick part (Goal 23, item 8).

Checked and clean: 2000 chaos runs (1000 seeds, plain and every opt-in feature) in Debug with
no problem logged; 500,000 damaged packs, PPMs and WAVs under AddressSanitizer; the benchmark
under AddressSanitizer, plain and with 4x MSAA and gamma; the game under AddressSanitizer for 5
minutes of random input; 15 minutes of random input on the Release game (memory and handles
flat, window drawing throughout, clean exit); 300 renderer restarts (memory bounded); the
full suite under AddressSanitizer; MSVC `/analyze` (only false alarms left).

Still needs a person at the machine (the screen was locked all night): entering exclusive
fullscreen, real controllers, frame pacing with vsync. Exclusive fullscreen and vsync pacing
were checked the next morning: see Goal 25.

## Goal 23: Platform Layer Audit
**Status:** Done (2026-12-14). How it all works: `docs/platform.md`. Items marked **Reconsider later** are listed under Open Decisions.

Measured (Release, 2026-12-14): an empty message poll costs 0.005 us, and each queued message
0.67 us (real mice merge their moves, so a queue that long doesn't happen). QPC ticks are 100 ns.
`Sleep(1)` takes 14.8 ms; a high-resolution waitable timer asked for 0.5 ms takes 1.25 ms.
Frame pacing with vsync was measured later (Goal 25): exact, 8.33 ms at 120 Hz.

Bugs and reliability:

1. **The game freezes while the window is dragged or resized.** Windows runs its own move loop
   inside `DispatchMessage`, so `platform_poll_events` doesn't return until the mouse is let go
   (measured: no frames for all of a 507 ms move). Audio keeps playing.
   **Decided: leave it.** Common in games; the 0.25 s frame clamp stops a catch-up burst after.
   The fixes were a window thread (a lock, and window calls handed across threads) or running a
   frame from a timer inside the window procedure (a callback, against the C++ standard).
2. **Presses shorter than one frame are lost.** The game only sees "down now", so a key that
   goes down and up between two polls is never seen (measured). **Not a problem.** The window
   is one frame (about 8 ms at 120 fps); a human tap lasts 50-100 ms.
3. **DPI.** Window borders are sized with the main monitor's DPI, not the DPI of the monitor the
   window opens on, and `WM_DPICHANGED` is ignored. On a 150% monitor a 1280x720 window gets a
   1274x703 client area, and the demo's 640x360 game drops from 2x to 1x with big black bars.
   The window size is also not scaled by DPI (tiny at 200%).
   **Fixed:** the window is sized after it is created, with the DPI of the monitor it opened on
   (`AdjustWindowRectExForDpi`), and on a DPI change (`WM_GETDPISCALEDSIZE`, `WM_DPICHANGED`)
   the client area keeps its size in pixels; only the borders change. Tests fake a move to a 150%
   monitor and back (165 checks). Not changed: the window is still not scaled by DPI (a pixel
   size, so tiny at 200%), and Windows won't make a window narrower than about 120 pixels.
   **Decided: the window stays a pixel size.** Games don't follow display scaling; if a window
   ever looks too small, pick its starting size from the monitor's size instead.
4. **Focus loss** resets the mouse position to (0, 0) (measured), and the game can't tell it lost
   focus (to pause or mute). **Done:** losing focus lets go of keys and buttons but keeps the
   mouse position; `platform_is_focused` (170 checks).
5. **Release builds open a console window** (`main()` entry point, console subsystem). Docs
   disagree on where the entry point goes (the repo doc says `WinMain` in `platform_win32.cpp`);
   tied to the file logging decision. **Done:** Release `pizzabox.exe` links with
   `/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup` (no console, still entering at `main`, so no
   `WinMain`); Debug and the tools keep the console. Release logs go nowhere until file logging
   is decided. Checked from the exe headers.

Missing features:

6. **Text input.** **Done:** `platform_set_text_input(platform, on)`; while on, text typed since
   the last poll is in `input.text` (UTF-8, up to 255 bytes, cut at a whole character), with
   surrogate pairs joined and control characters left to the keys. The system's input tool
   (Japanese, Chinese, Korean; `imm32`) is switched off while text input is off, so it can't open
   over the game. Tests send accents, an emoji, Chinese, a tab and a flood (189 checks). Text in
   the input tool's own box is not shown in the game while being composed; only finished text
   arrives.
7. **Window modes.** **Done:** `PlatformWindowMode` WINDOWED, BORDERLESS_FULLSCREEN,
   EXCLUSIVE_FULLSCREEN; `PlatformDescription.window_mode` (windowed if not set),
   `platform_set_window_mode`, `platform_set_window_size` (kept for later while fullscreen).
   Fullscreen windows cover their monitor (again after a DPI or resolution change); windowed
   comes back to its place and size. Exclusive: `renderer_set_exclusive_fullscreen` asks for it,
   taken at `begin_frame` while the window is shown and in front, again after alt-tab; no tearing
   flag while in it; left before the swap chain is released; the window minimizes when focus is
   lost (like a console pausing on its home menu). The demo cycles the modes with F11. Tests: the
   modes, borders, sizes, a hidden window not taking the display (211 checks). Entering it never
   actually worked until Goal 25 (borderless measured: 1920x1080, then back to 1280x720).
   **Reconsider later** which modes to offer and the default.
8. **Gamepad** (4 pads, sticks with deadzone, triggers, hot-plug, rumble). Docs disagree: the
   Claude Doc is controller first with last-used device tracking and button glyphs; the repo doc
   only has raw keyboard and mouse. **Done with SDL3 3.4.22, gamepads only**: XInput sees only
   Xbox-style pads, and SDL's drivers carry years of fixes for PlayStation, Switch and other
   controllers. Our window, keyboard and mouse stay our own code (keyboard and mouse arrive as
   messages to the window, so SDL could only do them by owning the window).
   `tools/build_sdl.bat` builds SDL once with Visual Studio's CMake (joystick, HIDAPI and sensor
   only; static C runtime) into `lib/SDL3-static.lib` (10.5 MB, committed) and `include/SDL3`
   (headers, license, revision); `build.bat` only links it. `src/platform/gamepad_sdl.cpp` is the
   only engine file that includes SDL. 4 slots kept while connected, buttons by position
   (SOUTH/EAST/WEST/NORTH), sticks -1..1 y down with a round 0.2 deadzone, triggers 0..1,
   controller family (XBOX, PLAYSTATION, NINTENDO, OTHER) for prompts, rumble, hot-plug; idle
   while unfocused. Cost: the exe grew from 0.24 to 2.0 MB, `platform_init` takes ~17 ms, a
   poll 0.7 us. Tests drive SDL's virtual gamepad: plug in and out, buttons, deadzone, trigger,
   rumble, focus (223 checks). Not tested with real controllers yet. Known (found 2026-12-14):
   SDL 3.4.22 leaks one handle each time its joystick part is started and stopped (plain
   `SDL_Init(SDL_INIT_JOYSTICK)` / `SDL_Quit` does it, with or without a window). Harmless for a
   game, which starts it once; could be reported upstream. **Reconsider later**: our own lean gamepad code, or SDL for the
   whole platform layer (e.g. when Linux starts).
9. **Action mapping and pressed/released.** Docs disagree: the Claude Doc puts it in the engine
   with TOML bindings and game code only asks about actions; this file said the game layer.
   **Done in the engine, kept very simple** (like Godot's Input Map): `src/input/input.hpp`.
   The game numbers its actions (an enum cast to `uint32_t`) and binds each to keys, mouse
   buttons, gamepad buttons or stick/trigger directions (`input_bind_*`, `input_clear_action`
   to rebind); `input_update` once per frame after polling; `input_is_down/pressed/released`,
   `input_get_value` (0 to 1, partial for sticks), `input_get_last_device`. Every connected
   gamepad drives every action (one player). Limits: 64 actions, 256 bindings. Bindings in code
   until the TOML parser is added. The demo now uses actions (pan by d-pad or stick, zoom by
   shoulders, debug shapes by Back). Tests: pressed/down/released, keys and buttons on one
   action, partial stick values, two gamepads, rebinding, limits, last device (239 checks); the
   real demo quits on a posted Escape and cycles window modes on posted F11 presses.
10. **More keys and buttons**: numpad, Delete/Insert/Home/End/PgUp/PgDn, punctuation, left/right
    modifiers apart, mouse buttons 4 and 5, horizontal wheel, and keys by physical position
    (WASD stays WASD on AZERTY). **Done:** 117 keys read by scan code (named after the US key in
    that spot), `platform_get_key_name` in the player's layout ("Left Windows", "Num 8"; F13-F24
    named by the engine), left/right modifiers apart, mouse BACK and FORWARD. Handled: Pause and
    Num Lock sharing a scan code, Windows' fake Shift presses around numpad keys, both Shifts
    released with one message, input without scan codes. `DELETE` is `DELETE_KEY` (a
    `windows.h` macro). Print Screen never reads as down (Windows only reports its release).
    Not handled: AltGr also reads as left Ctrl. Horizontal wheel left out. Tests fake a French
    keyboard, numpad against arrows, right Ctrl, fake Shift, Pause/Num Lock, side buttons and
    every key's name (182 checks).
11. **Cursor control**: hide/show, keep it inside the window, a "mouse is in the window" flag.
    **Done:** `platform_set_cursor_visible` (hidden over the drawing area only, through
    `WM_SETCURSOR`, no `ShowCursor` counter), `platform_set_cursor_confined` (`ClipCursor` to the
    drawing area while focused and not minimized; let go on alt-tab and at shutdown, back on
    return, follows moves and resizes), `input.mouse_in_window` (`TrackMouseEvent`). A confined
    cursor can't reach the title bar. Tests (197 checks) briefly clip the real cursor.
12. **Raw mouse** (relative motion): only for aiming with a hidden cursor; low priority in 2D.
    **Reconsider later.**
13. **Frame cap** when vsync is off or the window is in the background. Measured: an empty frame
    with vsync off runs at about 2290 fps and uses 42% of one CPU core (2% of a 20-core CPU); the
    loop mostly waits on the GPU. The cost is GPU power and heat drawing frames never shown.
    Would need the high-resolution timer, since `Sleep` is 15 ms coarse. **Reconsider later.**
14. **Window icon.** **Done:** icon resource 1 from `resources/pizzabox.rc` (`rc` in `build.bat`,
    linked into the game and the tests), big and small sizes for the taskbar and title bar;
    Windows' default if an exe has none. `resources/icon.ico` is a placeholder pizza slice
    (16-256 px) to replace with real art. Test: the window has the exe's icon (199 checks).
    Clipboard and dropped files: dropped (a game, not an app).
15. **Two update loops, like Unity and Godot.** **Done.** `game_update(game, delta_seconds)` runs
    once per frame (most game code: input, movement, camera, UI, animation);
    `game_fixed_update(game)` runs at a fixed 60 Hz (physics), before the frame's update, as in
    Unity and Godot. `GAME_STEP_SECONDS` is now `GAME_FIXED_STEP_SECONDS`. Animation time
    (`elapsed_seconds`) now moves every frame instead of in 60 Hz steps. Settles a doc
    disagreement: the repo doc said the whole update is fixed, the Claude Doc only physics.
    Test: each update moves only its own state (158 checks).

16. **Font: lowercase and non-ASCII letters.** Not platform, found here: typed text (item 6)
    arrives correctly, but the built-in 5x7 font draws lowercase as capitals and anything outside
    ASCII as '?', so "é" can't be shown. The Claude Doc plans TrueType fonts (non-ASCII as a maybe).
    **Later.**

Speed: nothing needed. Polling is free and input is already read right after the frame wait.
The only lever is the renderer's frame latency (1 instead of 2 cuts up to a frame of input lag);
measure vsync pacing with the screen unlocked first.

## Goal 22: Stress Test After The Renderer Features
**Status:** Done. `bin/benchmark.exe [msaa <samples>] [gamma]`.

- New stress cases: 100k-triangle moving mesh, 10k circles, 50k lines, 100 render target switches a frame, shader texture switches, and a game-like frame (82x47 tilemap, 1000 sprites, minimap render target, debug shapes, text) through a scrolling camera.
- Found and fixed: meshes (and the shapes built on them) read a vertex back from mapped GPU memory once per triangle. That memory is write-combined and very slow to read: 100k mesh triangles took 24.4 ms; now 1.5 ms. Circles 79.6 ms -> 1.9 ms CPU, lines 24.3 -> 1.9 ms, the game frame 0.67 -> 0.35 ms. Circles also turn their edge point instead of calling sin/cos per segment.
- 99th-percentile frame times, all four configurations (default, 4x MSAA, gamma, both): the worst case anywhere is 3.1 ms (100k rotated sprites); the game-like frame is 0.47-0.85 ms. 4x MSAA adds at most ~0.6 ms of GPU time; gamma correction costs nothing measurable.

## Goal 21: Compressed Textures (Renderer Side)
**Status:** Done for the renderer; an encoder tool is still to be chosen.

- `RendererTextureDescription.format`: RGBA8 (default), BC1, BC3, BC7, with `mip_levels` for precomputed mipmaps (the GPU can't build them for compressed formats). Field `rgba_pixels` renamed `pixels`. Compressed textures are immutable, sized in multiples of 4, and use the sRGB variants with gamma correction; SMOOTH ones must arrive premultiplied.
- Tests: hand-built BC1 and BC7 (mode 6) blocks decode to their colors, a 2-level BC7 texture uses its second level when drawn small, bad descriptions are refused (153 checks).
- Open: a build-time encoder (e.g. bc7enc_rdo or Microsoft's DirectXTex) to turn PNG art into BC7 for the pack. A dependency decision.

## Goal 20: Gamma-Correct Rendering (Opt-In)
**Status:** Done.

- `RendererDescription.gamma_correct` (default false). Textures, render targets, the game image and the anti-aliased image use `R8G8B8A8_UNORM_SRGB`; the flip-model back buffer stays UNORM but is written through an sRGB view. The vertex shader converts sRGB vertex colors to linear; clear colors are converted on the CPU.
- Tests (with 4x anti-aliasing on too): opaque texture, vertex, clear and render target colors unchanged; half-transparent white ~188 instead of 128; SMOOTH filtering in linear light (148 checks).

## Goal 19: Updatable Textures
**Status:** Done.

- `RendererTextureDescription.updatable` (default false) and `renderer_update_texture(texture, x, y, width, height, pixels)`. The batch is drawn first if it uses the texture, so earlier quads keep the old pixels. SMOOTH textures are premultiplied and get new mipmaps. Non-updatable textures and out-of-bounds regions are refused.
- Tests: before/after in one frame, partial region, whole texture, SMOOTH with mipmaps, refusals (143 checks).

## Goal 18: Debug Shapes
**Status:** Done.

- `renderer/shapes.hpp`: `shapes_draw_line`, `shapes_draw_rect_outline`, `shapes_draw_circle`, `shapes_draw_circle_outline`. Built on `renderer_draw_rect` / `renderer_draw_mesh`, so they batch and follow camera, blend mode, shader, scissor and render target; circles use about one segment per 4 pixels of edge (12 to 64).
- Demo: F1 toggles outlines, a ring and a line to the mouse.
- Tests read back lines, a diagonal, an outline, a circle and a ring, and check they batch (135 checks).

## Goal 17: Anti-Aliasing (Opt-In)
**Status:** Done.

- `RendererDescription.multisample_count` (1 = off by default; 2, 4, 8). The game image becomes a multisampled render target resolved before scaling to the window and before frame capture; without a fixed game size it is remade on resize. An unsupported count falls back to off with a warning.
- Tests: a turned square has no partly covered pixels without it and many with it, resize, fallback (129 checks). Measured on a triangle tip: 637 graded edge pixels at 8x against none.

## Goal 16: Meshes
**Status:** Done.

- `renderer_draw_mesh(texture, vertices, vertex_count, indices, index_count)` with `RendererVertex` (x, y, u, v, color). Texture 0 is untextured. A triangle with an index past the vertices is skipped with a warning. Triangles ride the quad batch (a quad with two equal corners), so camera, shaders, blend modes, scissor and render targets all apply.
- Demo: a waving flag, a 12x4 grid mesh.
- Tests: textured and vertex-colored meshes read back, bad indices, batching, camera, invalid texture (125 checks).

## Goal 15: Shader Textures (Masks)
**Status:** Done.

- `renderer_set_shader_textures(textures, count)`: up to 4 extra textures (t8-t11) custom shaders read with `sample_shader_texture(index, uv)`, which handles PIXEL and SMOOTH like `sample_slot`. Changing them starts a new batch; every frame starts with none. Destroying one in use flushes first; the render target being drawn into is left out with a warning.
- Masks are now a shader: `resources/shaders/round_mask.hlsl` cuts a quad to a mask texture's alpha. The demo's minimap is round.
- Tests: masking, a SMOOTH shader texture at index 1, a render target as a shader texture, batching, per-frame reset, destroy while in use, reading the current target (119 checks).

## Goal 14: HD Art Support (Opt-In)
**Status:** Done. Pixel art is unchanged by default.

- `RendererTextureDescription.filter`: PIXEL (default) or SMOOTH. SMOOTH textures are premultiplied on upload (through a fixed scratch buffer, no allocation), get a GPU-built mipmap chain, and are sampled with filtering; the shader turns them back into straight alpha, so everything downstream treats both kinds the same. A per-batch mask tells the shader which slots are smooth; both kinds share draws.
- `RendererDescription.scale_mode`: INTEGER (default) or FIT (any scale, smooth).
- Shader warnings now fail the build too, and the engine header's lines are reported under its own name. This caught an old warning in `sample_slot`.
- Tests: PIXEL stays crisp, SMOOTH blends, no fringe at see-through edges, mipmaps average a checkerboard, mixed batching, FIT placement (110 checks). Smooth sprites cost no more GPU time than pixel ones.

## Goal 13: Build-Time Shaders
**Status:** Done.

- `tools/compile_shaders.cpp` (the only code that links `d3dcompiler`) compiles the engine's vertex and default pixel shaders into `obj/generated/renderer_shaders.hpp`, every `resources/shaders/*.hlsl` into a `.cso` beside it, and the engine tests' shaders (`tools/test-shaders`) into `obj/test-shaders`. A compile error stops `build.bat`.
- `renderer_create_shader(name, bytecode, size)`; `resource_manager_load_shader` loads `.cso`. The engine header/footer text lives in `src/renderer/shader_source.hpp`.
- The game exe no longer depends on `d3dcompiler_47.dll` and compiles nothing at startup.
- Vulkan later: the same tool can emit SPIR-V.

## Goal 12: Render Targets
**Status:** Done.

- `renderer_create_render_target(width, height)` returns a normal texture handle that can also be drawn into; destroyed with `renderer_destroy_texture`. `renderer_set_render_target(target)` (0 = the game image) resets camera and scissor to the target's pixels; `renderer_clear(color)` fills the current target. Targets keep their contents across frames. Drawing a target into itself is skipped with a warning.
- New blend mode PREMULTIPLIED_ALPHA for drawing targets that hold see-through drawing.
- The fixed-resolution game image now uses the same render target code.
- Demo: a minimap of the whole world at quarter size with a box for the camera's view.
- Tests: contents, persistence across frames, camera and scissor inside a target, self-draw, premultiplied colors, destroying the current target, refusing normal textures, per-frame reset, batching (98 checks).

## Goal 11: Scissor
**Status:** Done.

- `renderer_set_scissor(rect)` / `renderer_clear_scissor()`: rect in game pixels, rounded to whole pixels and clamped to the game image; every frame starts without one. Done by the GPU, free per quad; a change starts a new batch.
- Demo: a scrolling list in a panel, cut at the panel's edge.
- Tests: exact edges, screen space under a camera, rotated sprites, empty and off-screen rects, batching, reset per frame (84 checks).

## Goal 10: Sprite Flip/Rotation And Blend Modes
**Status:** Done.

- `renderer_draw_sprite`: flip x/y, rotation around a pivot, tint, texture region (empty = whole texture). Batches with everything else. 100k rotated+flipped sprites: 1.75 ms a frame; unrotated sprites skip the trig.
- `renderer_set_blend_mode`: ALPHA, ADDITIVE, MULTIPLY. The engine wraps every pixel shader (custom ones too) with a footer so MULTIPLY respects alpha.
- Demo: spinning red block, flipping green block, multiplied shadows, additive glow.
- Tests read back flips, a quarter turn, a pivoted half turn and each blend mode's exact color (75 checks).

## Goal 9: Camera And Fixed Game Resolution
**Status:** Done.

- Pixels are the only unit (like Godot 2D), y down.
- `RendererDescription.game_width/height`: a fixed game resolution, scaled up by whole numbers with black bars; `renderer_window_to_game` turns the mouse into game pixels.
- `renderer_set_camera` / `renderer_set_screen_space`: a per-batch view transform in the vertex shader; a camera change splits the batch. `renderer/camera.hpp`: world/game conversion, visible rect, visibility test.
- No pixel-snap option: with point sampling and axis-aligned quads the rasterizer already lands every sprite on whole pixels. It matters once sprites rotate or use linear filtering.
- Demo: 640x360 game in a 1280x720 window; arrows/WASD pan, mouse wheel zooms 1-4x, a marker follows the mouse in world pixels.
- Tests: camera placement and zoom read back pixel by pixel, screen space, batching, camera math, fixed resolution capture and window-to-game conversion (57 checks).

## Goal 8: Compare With Godot
**Status:** Done. `python tools/compare_godot.py` (after `build.bat release`) runs the same scenes in pizzabox and in Godot 4.7.2 (exported release build, `tools/godot-comparison`) and prints them side by side. Same window, textures, sprite counts and scatter formula, vsync off. Godot runs each scene three ways: `draw` (one `_draw()` call, like pizzabox), `nodes` (a `Sprite2D` each) and `multimesh` (Godot's fastest path).

Average frame time, RTX 4060 laptop, 2026-12-14. Godot's best of its 3 variants and 2 renderers (Compatibility, Forward+ D3D12):

| Scene | pizzabox | Godot best | Godot slower by |
| --- | --- | --- | --- |
| sprites 1k | 0.29 ms | 0.42 ms (multimesh) | 1.4x |
| sprites 10k | 0.32 ms | 3.80 ms (multimesh) | 12x |
| sprites 100k | 1.07 ms | 28.3 ms (multimesh) | 26x |
| sprites 10k, 3 textures mixed | 0.32 ms | 5.68 ms (multimesh) | 18x |
| rects 10k | 0.32 ms | 3.94 ms (multimesh) | 12x |
| rects 100k | 1.11 ms | 40.7 ms (multimesh) | 37x |

- Most of Godot's time is CPU: GDScript computing positions and the scene tree pushing them. Its GPU time is also 5-15x higher at 100k sprites (4.4-14 ms against 0.88 ms).
- Executable size: pizzabox 0.2 MB, Godot export 109 MB.
- Averages include this laptop's occasional ~0.5 s GPU stalls, which hit both engines; look at p99 as well when rerunning.

## Open Decisions (for the user)

- **Which design doc wins**: the Claude Doc outline or `docs/pizzabox_design_architecture.md` (see `CLAUDE.md`). Blocks entities, physics, tilemap format and logging. Gamepads and actions are settled (Goal 23: SDL3 for gamepads, actions in the engine, two updates); if the Claude Doc is kept, its "native only, no SDL" rule and XInput plan need updating to match.
- **Platform, to reconsider later (Goal 23)**: which window modes to offer and the default (7);
  SDL for gamepads against our own lean code or SDL for the whole platform layer (8); raw mouse
  (12); a frame cap (13); a font with lowercase and non-ASCII letters (16).
- **Platform, needs a person at the machine**: real controllers (Xbox, PlayStation, Switch, the
  8BitDo pads). Exclusive fullscreen and vsync pacing were checked in Goal 25.
- **BC7 encoder**: the renderer loads BC1/BC3/BC7, but nothing compresses art yet. Pick a build-time encoder library (e.g. bc7enc_rdo, or Microsoft's DirectXTex) or skip compression.
- **Vulkan backend**: on hold until there is a Linux machine. The shader tool would also emit SPIR-V.
- **File logging**: both design docs want a log file, but the C++ standard forbids keeping a `FILE*` open in a global. Decide how (or whether) to log to a file. More pressing now: Release builds have no console (Goal 23, item 5), so their logs go nowhere.
- **Keep or revert** meshes, updatable textures, gamma correction and compressed textures: they were built though only shader textures, anti-aliasing and debug shapes were asked for. All opt-in or separate calls.
- **Claude Doc decision log** still says "OpenGL on Linux"; update it to "Vulkan on Linux, on hold" if that doc is kept.

## Future Goals
- Tilemap + collision
- Overworld movement + encounters
- Battle system
- Monster database (TOML)
- Save system
- Editor tools with ImGui
- `build.sh` for Linux (maybe a "nob"-style C++ build instead)

**Next Action**: Pick which design doc is authoritative (see `CLAUDE.md`). `docs/pizzabox_design_architecture.md` still describes the old `Struct_Action(Struct* s)` naming.
