# pizzabox platform layer

How the platform layer works and how to use it: the window, the frame loop, keyboard, mouse, text,
gamepads, actions and timing. Read this before changing or using the platform. The API reference
is the comment above every call in `src/platform/platform.hpp` and `src/input/input.hpp`; this doc
is the part the comments can't hold: how the pieces fit, what costs what, and why things are the
way they are.

Files:

| File | What it is |
| --- | --- |
| `src/platform/platform.hpp` | The whole public platform API. OS-independent. |
| `src/platform/platform_win32.cpp` | Windows: window, messages, keyboard, mouse, text, cursor, DPI, timing. |
| `src/platform/gamepad_sdl.cpp` | Gamepads through SDL3. The only engine file that includes SDL. |
| `src/input/input.hpp` | Actions: game controls bound to keys, mouse and gamepad. |
| `src/core/game.hpp` | The two updates: per frame and fixed step. |
| `resources/pizzabox.rc`, `resources/icon.ico` | The game icon (a placeholder pizza slice). |
| `tools/build_sdl.bat` | Builds SDL once into `lib/SDL3-static.lib` and `include/SDL3`. |
| `tools/engine_tests.cpp` | Engine tests; platform tests send the window the messages Windows would. |

## Decisions

- **Our own Win32 code for the window, keyboard and mouse; SDL3 for gamepads only.** Keyboard and
  mouse input arrive as messages to the window, so only the code that owns the window can read
  them; gamepads are devices any code can read. SDL's controller drivers (PlayStation, Switch,
  clones, Bluetooth quirks) carry years of fixes, so it isn't worth redoing them. To reconsider
  later: our own lean gamepad code, or SDL for the whole platform layer (e.g. for Linux).
- **Two updates, like Unity and Godot.** `game_update(game, delta)` once per frame for most game
  code; `game_fixed_update(game)` at a fixed 60 Hz for physics. Input is read once per frame.
- **Actions live in the engine** (like Godot's Input Map), kept small. Game code asks about
  actions, not keys.
- **Keys are physical positions.** `PlatformKey::W` is the key above S on every layout. Names for
  the player come from `platform_get_key_name`.
- **The window size is in pixels.** It doesn't grow with Windows' display scaling (games don't);
  borders follow the DPI of the monitor the window is on.
- **Three window modes**: windowed, borderless fullscreen, exclusive fullscreen. To reconsider
  later: which to offer and the default.
- **Left as is, on purpose:** the game stops drawing while the window is dragged or resized
  (Windows' own move loop; fixing it needs a window thread); a key pressed and released within
  one frame is missed (a frame is ~8 ms; a tap is 50-100 ms).

## Frame

```cpp
renderer_wait_for_frame(&renderer);   // top of the loop
platform_poll_events(&platform);      // window messages, keys, mouse, text, gamepads
input_update(&input, platform);       // actions, after polling
if (platform_should_quit(platform)) { break; }
if (platform.width == 0 || platform.height == 0)   // minimized
{
    platform_wait_for_events(&platform);           // sleep until a message
    platform_get_delta_seconds(&platform);         // don't count the sleep
    continue;
}
renderer_resize(&renderer, platform.width, platform.height);
float delta = platform_get_delta_seconds(&platform);   // clamp it (main.cpp uses 0.25 s)
step_accumulator += delta;
while (step_accumulator >= GAME_FIXED_STEP_SECONDS)    // physics, 0 or more times
{
    game_fixed_update(&game);
    step_accumulator -= GAME_FIXED_STEP_SECONDS;
}
game_update(&game, delta);                              // everything else, once
// draw, blending the last two physics steps by step_accumulator / GAME_FIXED_STEP_SECONDS
```

- Input is read right after the frame wait, the latest point before the frame is built.
- `platform.input` holds the state for this frame: keys and buttons down now, mouse position,
  wheel notches and typed text since the last poll, every gamepad.
- Pressed and released come from actions (`input_is_pressed`), which compare two frames.

## Window

| Call | Does |
| --- | --- |
| `platform_init(platform, { title, width, height, window_mode })` | Creates the window **hidden**, sized so its drawing area is width x height pixels. A title over 255 UTF-16 units is cut at a whole character. |
| `platform_show_window` | Shows it. Call after the first frame is drawn, so it never shows up blank. |
| `platform_set_window_mode` | WINDOWED, BORDERLESS_FULLSCREEN or EXCLUSIVE_FULLSCREEN. |
| `platform_set_window_size` | The windowed drawing area, e.g. from a settings menu. Kept for later while fullscreen. |
| `platform_is_focused` | False after alt-tab or a click elsewhere: pause or mute if the game wants. |
| `platform_should_quit` | True once the window is closed (X button, Alt+F4). |

- **Size changes** arrive in `platform.width` / `height`; pass them to `renderer_resize`.
  0 x 0 means minimized.
- **Window modes.** Borderless covers the window's monitor without borders and keeps running and
  visible when the player uses another window or monitor. Exclusive does the same, then the
  renderer takes the display: call `renderer_set_exclusive_fullscreen(renderer, true)` with it
  (and false when leaving), **before** `platform_set_window_mode`, so DXGI puts its saved window
  back before the platform restores the windowed one. The renderer enters it while the window is shown and in front, again
  after alt-tab. Exclusive minimizes when focus is lost, and the game sleeps until it is
  restored. Going back to windowed restores the window's last place and size. Fullscreen windows
  cover their monitor again after a DPI or resolution change. The demo cycles modes with F11.
- **DPI.** The process is per-monitor DPI aware (no blurry stretching). The window's borders are
  sized for the DPI of its own monitor, and when it moves to a monitor with another DPI its
  drawing area keeps its size in pixels. Without this a 1280x720 window on a 150% monitor came
  out 1274x703, and a 640x360 game dropped from 2x to 1x.
- **Focus loss** lets go of every key and mouse button (their key-up never arrives), reads
  gamepads as idle, and keeps the mouse position. The game keeps running.
- **Minimized**: size 0 x 0; the loop should sleep in `platform_wait_for_events`. A size or mode
  set while minimized is kept, and shows when the window is restored.
- **Bad values** (a key, button, axis or mode past its list, from bad data or a wrong cast) are
  refused or read as nothing, never used as an index.
- **Dragging or resizing the window stops the game loop** until the mouse is let go (measured:
  no frames during a 507 ms move). Audio keeps playing. The clamped delta stops a catch-up
  burst afterwards.
- Alt, F10, Alt+Space and Alt+letter don't open the window menu (it would stop the game);
  Alt+F4 still closes. Alt+Enter does nothing (DXGI's own fullscreen switch is turned off).
- **Icon**: icon resource 1 in the exe (`resources/pizzabox.rc`, compiled by `rc` in
  `build.bat`). Replace `resources/icon.ico` with real art (16 to 256 px in one file).
- **Console**: Release `pizzabox.exe` has none (Windows subsystem, still entering at `main`);
  Debug and the tools keep it for the log. Release logs go nowhere until file logging exists.

## Keyboard

- `platform_is_key_down(platform, PlatformKey::W)`. 117 keys: letters, digits, punctuation,
  F1-F24, arrows and the block above them, numpad, locks, Print Screen, Pause, Menu, left and
  right Shift/Ctrl/Alt/Windows apart.
- Keys are read by **scan code** (physical position), named after the US key in that spot. On a
  French keyboard the key labeled Z reads as `PlatformKey::W`, so WASD movement works everywhere.
- `platform_get_key_name(key, name, capacity)` gives the key's label in the player's layout
  (UTF-8): "Q" for `PlatformKey::A` on French, "Left Windows", "Num 8". Use it in rebinding menus
  and prompts.
- `DELETE_KEY`, not `DELETE`: `windows.h` defines `DELETE` as a macro.
- Handled Windows quirks: Pause and Num Lock share a scan code; Windows sends fake Shift presses
  around numpad keys with Num Lock on (ignored); with both Shifts held only one key-up arrives;
  input made by programs may carry no scan code (looked up from the virtual key).
- Known: Print Screen and Pause never read as down (Windows reports Print Screen's release only,
  and Pause pressed and let go at once). AltGr on European layouts also reads as left Ctrl.

## Mouse

- `platform.input.mouse_x/y`: window pixels, top-left 0, 0. Turn them into game or world pixels
  with `renderer_window_to_game` and `camera_game_to_world` (see `docs/renderer.md`).
- `platform_is_mouse_button_down`: LEFT, RIGHT, MIDDLE, BACK, FORWARD (the side buttons).
  Holding a button captures the mouse, so a drag that leaves the window still gets its release.
- `platform.input.mouse_wheel`: notches since the last poll, positive away from the user.
- `platform.input.mouse_in_window`: whether the mouse is over the drawing area.
- `platform_set_cursor_visible(false)`: no cursor over the drawing area (for a game-drawn one);
  it still shows over the borders.
- `platform_set_cursor_confined(true)`: the cursor can't leave the drawing area while the window
  has focus (let go on alt-tab, back on return). It can't reach the title bar either.
- Not supported: raw (relative) mouse motion; to reconsider later.

## Text input

```cpp
platform_set_text_input(&platform, true);    // a name field opens
...each frame: append platform.input.text (UTF-8, platform.input.text_length bytes)
...Backspace, Enter, arrows: read as keys or actions
platform_set_text_input(&platform, false);   // back to play
```

- Accents, other alphabets, emoji and the system input tool for Japanese, Chinese and Korean
  all arrive as finished UTF-8 characters. Control characters (Tab, Enter, Backspace) are not
  text.
- The input tool is **off** while text input is off, so it can't open over the game when a
  Japanese player presses keys during play.
- Up to 255 bytes per frame. Once a character doesn't fit, the rest of that frame's text is
  dropped, so the text is cut cleanly.
- The built-in font draws lowercase as capitals and anything outside ASCII as '?': text arrives
  correctly but accents and other alphabets can't be shown yet (tasks file, item 16).

## Gamepads

- Up to 4 (`PLATFORM_GAMEPAD_COUNT`), each in `platform.input.gamepads[i]`; a gamepad keeps its
  slot while connected, and a new one takes the first free slot. Plugging in and out while
  running works.
- `platform_is_gamepad_button_down(platform, index, PlatformGamepadButton::SOUTH)`. Buttons are
  **positions**: SOUTH is A on Xbox, Cross on PlayStation, B on Switch. Bind by position, show
  labels by `PlatformGamepad.type` (XBOX, PLAYSTATION, NINTENDO, OTHER).
- `platform_get_gamepad_axis`: sticks -1 to 1 with y positive down (like the screen), triggers
  0 to 1. Sticks have a round 0.2 deadzone: within it they read 0, past it the rest is spread
  over 0 to 1, in the stick's direction (diagonals aren't cut).
- `platform_set_gamepad_rumble(platform, index, low, high, seconds)`: heavy and light motor,
  0 to 1.
- While the window is unfocused, gamepads read as idle (still connected).
- SDL is told to accept input with no SDL window (`SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS`);
  focus is the platform's job.
- **Updating SDL**: download a source release, run `tools\build_sdl.bat <source folder>` from a
  VS developer prompt, rebuild, run the tests. It builds only joystick, HIDAPI and sensor
  support, with the static C runtime (`/MT`, like `build.bat`). `build.bat` only links the
  `.lib`; it never runs CMake. Current: SDL 3.4.22 (`include/SDL3/REVISION.txt`).

## Actions

```cpp
enum class Action : uint32_t { JUMP, LEFT, RIGHT };

InputState input = {};
input_bind_key(&input, (uint32_t)Action::JUMP, PlatformKey::SPACE);
input_bind_gamepad_button(&input, (uint32_t)Action::JUMP, PlatformGamepadButton::SOUTH);
input_bind_gamepad_axis(&input, (uint32_t)Action::RIGHT, PlatformGamepadAxis::LEFT_X, 1.0f);
input_bind_gamepad_axis(&input, (uint32_t)Action::LEFT, PlatformGamepadAxis::LEFT_X, -1.0f);

// each frame, after platform_poll_events
input_update(&input, platform);
if (input_is_pressed(input, (uint32_t)Action::JUMP)) { ... }
float move = input_get_value(input, (uint32_t)Action::RIGHT) -
             input_get_value(input, (uint32_t)Action::LEFT);   // keys 1, sticks partway
```

- An action can have any number of bindings; its value is the strongest one. It is down at
  0.5 or more (`INPUT_PRESS_THRESHOLD`), so a stick direction or trigger can drive a button-like
  action too.
- `input_is_pressed` / `input_is_released` are true for the one frame the action changed. Read
  them in the per-frame update. A fixed step can run 0 times in a frame (at high frame rates)
  or twice, so a press read inside `game_fixed_update` can be missed or seen twice.
- Rebinding: `input_clear_action`, then bind again.
- `input_get_last_device`: GAMEPAD once any gamepad button or stick is used, KEYBOARD_MOUSE once
  a key, mouse button, the wheel or a mouse move is. For switching on-screen prompts.
- Every connected gamepad drives every action (one player). Local multiplayer would need
  per-gamepad actions; not built.
- Bindings are set in code; a TOML bindings file comes with the TOML parser.
- The demo binds its controls from tables (`DEMO_KEY_BINDINGS` and friends in `main.cpp`).

## Timing

- `platform_get_delta_seconds`: seconds since the previous call (QPC, 100 ns ticks). Call it once
  per frame; clamp long stalls (a breakpoint, a window drag).
- `platform_get_seconds`: seconds since `platform_init`.
- There is no frame cap: with vsync off the loop runs as fast as the GPU allows (an empty frame:
  ~2290 fps, 42% of one CPU core; the cost is GPU power drawing frames never shown). A cap would
  need a high-resolution waitable timer, since `Sleep` is ~15 ms coarse. To reconsider later.

## Limits

| Limit | Value |
| --- | --- |
| Windows | 1 |
| Keys | 117 |
| Mouse buttons | 5 |
| Gamepads | 4 |
| Typed text per frame | 255 bytes |
| Actions | 64 |
| Bindings | 256 |
| Smallest window width | ~120 pixels (Windows' minimum) |

## Performance

Measured on the RTX 4060 laptop, Release, 2026-12-14:

| What | Cost |
| --- | --- |
| `platform_poll_events`, nothing queued | 0.7 us (0.005 us before SDL; the rest is SDL's pump) |
| Each queued window message | 0.67 us |
| `platform_init` (window and SDL) | ~17 ms |
| Exe size with SDL | 2.0 MB (0.24 MB before) |

Polling is not worth optimizing. Input is already read at the latest point; the only lever left
for input lag is the renderer's frame latency (2 frames).

## Testing

- `bin/engine_tests.exe`. Platform tests use the hidden test window and send it the messages
  Windows would (`WM_KEYDOWN` with scan codes, `WM_CHAR`, `WM_DPICHANGED`, focus, cursor), so they
  need no person at the keyboard. Gamepad tests attach SDL's virtual gamepad (buttons, sticks,
  triggers, rumble, plugging in and out). Action tests feed made-up `PlatformState` input. The
  cursor tests briefly clip the real cursor; the minimized-window tests briefly show the window.
- **Misuse tests**: values past every key, button, axis and mode list; text filling the frame's
  buffer; size and mode changes while minimized; titles too long or not UTF-8; a failed init.
- **Storm and chaos**: 30,000 random input messages mixed with mode, cursor and text changes;
  3000 frames of random device states through random action bindings.
- **Leak tests**: 20 platform starts and stops; nothing may leak but SDL's own known handle.
- The tests link the game's icon and include SDL for the virtual gamepad.
- Real-app checks: start `bin/pizzabox.exe` and post messages to its window (Escape quits through
  the QUIT action; F11 cycles window modes). Hold posted keys longer than a frame.
- **Exclusive fullscreen** (needs the window in front, so it is skipped on a locked screen): it
  is really taken, given back when the window is minimized as alt-tab does, taken again on
  return and left on request, logging nothing; the exe has the two-GPU exports. Checked by hand
  on the demo (2026-12-14): F11 twice gives exclusive fullscreen (Windows reports a Direct3D
  fullscreen program), alt-tab minimizes, returning takes it again, F11 goes back to the window.
- **Frame pacing with vsync** (measured 2026-12-14, 120 Hz screen, 600 frames each): windowed,
  borderless and exclusive all hold 8.33 ms a frame, p99 under 9 ms, no missed frames.
- **Not checked yet (need a person at the machine):** real controllers (Xbox, PlayStation,
  Switch, the 8BitDo pads).
