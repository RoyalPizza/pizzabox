#include "audio/audio.hpp"
#include "core/file.hpp"
#include "core/game.hpp"
#include "core/log.hpp"
#include "input/input.hpp"
#include "memory/arena.hpp"
#include "platform/platform.hpp"
#include "renderer/camera.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shapes.hpp"
#include "resources/resource_manager.hpp"
#include "ui/font.hpp"

// The tests drive a virtual SDL gamepad, so they include SDL too (the engine only does in
// platform/gamepad_sdl.cpp).
#include <SDL3/SDL.h>

#include <windows.h>
#include <dxgi1_6.h>
#include <imm.h>
#include <psapi.h>
#include <xaudio2.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <array>

// Engine checks that need no screen: each test logs its failures and the program exits non-zero
// if any failed. The window is created hidden.
// Usage: engine_tests             every test
//        engine_tests fuzz N      only the parser fuzzer, for N rounds (for long runs, e.g. under
//                                 AddressSanitizer)
//        engine_tests chaos N     only the renderer chaos test, with N different seeds

constexpr int32_t WINDOW_SIZE = 64;
constexpr uint32_t TEST_PIXEL = 0xff00ff00;
constexpr uint32_t MANY_TEXTURES = 1000;
constexpr uint64_t TEST_ARENA_SIZE = 8192;
constexpr uint64_t TEST_ALIGNMENT = 256;

// Arena edge cases and a randomized run: many allocations of random sizes and alignments, each
// filled with its own byte and checked afterwards for overlap.
constexpr uint64_t TEST_ARENA_PAGE_ALIGNMENT = 4096;
constexpr uint64_t TEST_ARENA_IMPOSSIBLE_SIZE = 1ull << 62;
constexpr uint32_t TEST_ARENA_EXTRA_TAGS = 70;
constexpr uint64_t TEST_ARENA_RANDOM_SIZE = 1ull << 20;
constexpr uint32_t TEST_ARENA_RANDOM_ROUNDS = 20;
constexpr uint32_t TEST_ARENA_RANDOM_BLOCKS = 400;
constexpr uint32_t TEST_ARENA_MAX_BLOCK = 4096;
constexpr uint32_t TEST_ARENA_MAX_ALIGNMENT_SHIFT = 12;
constexpr uint64_t TEST_RANDOM_SEED = 0x9e3779b97f4a7c15ull;

// Resource tests write their files here (obj/ is not in git). Packs, PPM textures and WAV sounds
// are built in memory, valid and broken, and loaded through the real resource manager.
#define TEST_RESOURCE_FOLDER "obj/test-resources"
constexpr const char* TEST_PACK_PATH = TEST_RESOURCE_FOLDER "/test.pak";
constexpr const char* TEST_PPM_PATH = TEST_RESOURCE_FOLDER "/test.ppm";
constexpr const char* TEST_BAD_PPM_PATH = TEST_RESOURCE_FOLDER "/bad.ppm";
constexpr const char* TEST_MISSING_PACK = TEST_RESOURCE_FOLDER "/missing.pak";
constexpr uint64_t TEST_RESOURCE_ARENA_SIZE = 1ull << 20;
constexpr uint64_t TEST_FILE_CAPACITY = 4096;
constexpr const char* TEST_PACK_TEXTURE = "t.ppm";
constexpr const char* TEST_PACK_SOUND = "a.wav";
constexpr const char* TEST_TWO_PIXEL_PPM = "P3\n# a comment\n2 1\n15\n15 0 0  0 15 0\n";
constexpr uint64_t TEST_HUGE_DATA_SIZE = 0xfffffffffffffff0ull;
constexpr uint32_t TEST_PACK_HEADER_SIZE = 12;
constexpr uint32_t TEST_PACK_ENTRY_SIZE_OFFSET = 8;
constexpr uint32_t TEST_LONG_PATH_LENGTH = 200;
constexpr float TEST_PPM_RECT_SIZE = 16.0f;
constexpr int32_t TEST_PPM_LEFT_PIXEL = 4;
constexpr int32_t TEST_PPM_RIGHT_PIXEL = 12;

// WAV files: a 44-byte header (RIFF, a 16-byte fmt chunk, the data chunk header) then samples.
constexpr uint32_t TEST_WAV_HEADER_SIZE = 44;
constexpr uint32_t TEST_WAV_RATE = 22050;
constexpr uint32_t TEST_WAV_SAMPLE_BYTES = 64;
constexpr uint32_t TEST_WAV_CHANNELS_OFFSET = 22;
constexpr uint32_t TEST_WAV_RATE_OFFSET = 24;
constexpr uint32_t TEST_WAV_BITS_OFFSET = 34;
constexpr uint32_t TEST_WAV_FORMAT_OFFSET = 20;
constexpr uint32_t TEST_WAV_DATA_SIZE_OFFSET = 40;
constexpr uint16_t TEST_WAV_EXTENSIBLE = 0xfffe;

// Random damage to valid files: the parsers must refuse or accept, never crash, and a failed
// pack must give its memory back.
constexpr uint32_t TEST_FUZZ_ROUNDS = 600;

// Shaders through the resource manager, a full texture table, and the platform's lifecycle.
constexpr const char* TEST_SHIPPED_SHADER = "resources/shaders/shimmer.cso";
constexpr const char* TEST_PACK_SHADER = "s.cso";
constexpr DWORD TEST_TIMER_SLEEP_MILLISECONDS = 30;
constexpr float TEST_TIMER_LOW_SECONDS = 0.025f;
constexpr float TEST_TIMER_HIGH_SECONDS = 0.5f;
constexpr double TEST_WAIT_LIMIT_SECONDS = 1.0;
constexpr uint32_t TEST_GPU_TIMING_FRAMES = 12;
constexpr double TEST_GPU_TIMING_LIMIT_MILLISECONDS = 1000.0;
constexpr int TEST_FUZZ_ARGUMENTS = 3;
constexpr uint32_t TEST_FUZZ_MAX_DAMAGE = 6;

// Renderer misuse: more reuses of one slot than a 16-bit generation holds, handles the game never
// got (the renderer's own textures), sizes that overflow, values that aren't enum members, NaN,
// and a window size the GPU refuses (which stops the renderer).
// The first handle is destroyed (+1) and the slot then reused this many times: with a 16-bit
// generation the next texture there would get the first handle's generation back.
constexpr uint32_t TEST_STALE_ROUNDS = 65535;

// The slot part of a texture handle (its low 9 bits, see renderer_directx11.cpp).
constexpr uint32_t TEST_HANDLE_SLOT_MASK = 0x1ff;
constexpr uint32_t TEST_GUESSED_HANDLES = 32;
constexpr int32_t TEST_REFUSED_WINDOW = 100000;
constexpr uint32_t TEST_NOT_A_BLEND_MODE = 7;
constexpr int32_t TEST_FIXED_GAME_WIDTH = 32;
constexpr int32_t TEST_FIXED_GAME_HEIGHT = 24;

// Platform misuse: values past every list, text filling the frame's buffer exactly, a window
// changed while minimized, and platform_init with odd titles.
constexpr uint32_t TEST_NOT_AN_ENUM = 500;
constexpr uint32_t TEST_TEXT_FILLER_CHARACTERS = 126;
constexpr wchar_t TEST_TWO_BYTE_CHARACTER = 0x00e9;
constexpr wchar_t TEST_THREE_BYTE_CHARACTER = 0x20ac;
constexpr uint32_t TEST_LONG_TITLE_REPEATS = 200;
constexpr int32_t TEST_MAX_TITLE_UNITS = 255;
constexpr wchar_t TEST_REPLACEMENT_CHARACTER = 0xfffd;

// Renderer chaos: frames of random but valid calls (every draw kind, state change, target,
// shader, update, destroy and remake, resize) must log no problem at all; in Debug builds that
// includes every message from Direct3D's debug layer.
constexpr uint32_t TEST_CHAOS_FRAMES = 240;
constexpr uint32_t TEST_CHAOS_MAX_CALLS = 400;
constexpr uint32_t TEST_CHAOS_TEXTURES = 6;
constexpr uint32_t TEST_CHAOS_TARGETS = 3;
constexpr uint32_t TEST_CHAOS_TEXTURE_SIZE = 8;
constexpr uint32_t TEST_CHAOS_MESH_VERTICES = 9;
constexpr uint32_t TEST_CHAOS_MESH_INDICES = 24;
constexpr uint32_t TEST_CHAOS_TEXT_LENGTH = 24;
constexpr uint32_t TEST_CHAOS_CALL_KINDS = 24;
constexpr float TEST_CHAOS_SPAN = 96.0f;
constexpr float TEST_CHAOS_FAR = 1.0e7f;
constexpr int32_t TEST_CHAOS_MIN_WINDOW = 16;
constexpr int32_t TEST_CHAOS_MAX_WINDOW = 200;

// Reading the window's own pixels (what the player sees, not the game image): PrintWindow with
// PW_RENDERFULLCONTENT copies Direct3D content too.
constexpr UINT TEST_PRINT_FULL_CONTENT = 0x2;
constexpr uint32_t TEST_WINDOW_FRAMES = 4;
constexpr uint32_t TEST_MIN_RED_PERCENT = 25;

// Leak checks: the renderer and the platform are started and stopped many times; afterwards the
// process must hold about what it held before. Driver and allocator memory moves by up to ~20 MB
// on its own (measured over 300 restarts: it rises and falls but doesn't climb), so each renderer
// round leaves 16 big textures and targets (~16 MB) for shutdown to free: a leak of them would
// show as hundreds of MB. The warmup is long because the NVIDIA driver, when its GPU owns the
// screen, adds handles over the first ~20 restarts (measured: +30, then flat for 200 more).
constexpr uint32_t TEST_LEAK_WARMUP = 20;
constexpr uint32_t TEST_LEAK_RENDERER_ROUNDS = 30;
constexpr uint32_t TEST_LEAK_CONFIRM_ROUNDS = 10;
constexpr uint32_t TEST_LEAK_PLATFORM_ROUNDS = 20;
constexpr uint32_t TEST_LEAK_TEXTURES = 16;
constexpr int32_t TEST_LEAK_TEXTURE_SIZE = 512;
constexpr uint64_t TEST_LEAK_MAX_PRIVATE_BYTES = 64ull << 20;
constexpr uint64_t TEST_LEAK_MAX_GPU_BYTES = 64ull << 20;
constexpr uint32_t TEST_LEAK_MAX_HANDLES = 12;
constexpr uint32_t TEST_LEAK_MAX_GUI_OBJECTS = 8;

// SDL 3.4.22 itself leaks one handle each time its joystick part is started and stopped (found
// tonight; plain SDL_Init/SDL_Quit does it too). Games start it once, so only these restarts see
// it: the platform check allows exactly that much.
constexpr uint32_t TEST_SDL_HANDLES_PER_RESTART = 1;

// Message storm: random input messages with random parameters (only messages whose parameters
// are plain numbers: real Windows never posts the pointer-carrying ones). Action chaos: random
// bindings over random device states.
constexpr uint32_t TEST_STORM_ROUNDS = 200;
constexpr uint32_t TEST_STORM_MESSAGES = 150;
constexpr uint32_t TEST_ACTION_CHAOS_FRAMES = 3000;
constexpr uint32_t TEST_ACTION_CHAOS_ACTIONS = 12;

// Audio: a one-second sound fills every voice; more sounds cut off the oldest. Skipped without
// an audio device.
constexpr uint32_t TEST_SOUND_BYTES = 88200;
constexpr uint32_t TEST_SOUND_RATE = 44100;
constexpr DWORD TEST_SOUND_SETTLE_MILLISECONDS = 50;

struct TestResources
{
    uint64_t private_bytes;
    uint64_t gpu_bytes;
    uint32_t handles;
    uint32_t gdi_objects;
    uint32_t user_objects;
};
constexpr float FONT_SCALE = 2.0f;

// The game's two updates: a 120 fps frame (half a fixed step) and three fixed steps.
constexpr uint64_t TEST_GAME_ARENA_SIZE = 4096;
constexpr float TEST_FRAME_SECONDS = 1.0f / 120.0f;
constexpr uint32_t TEST_FIXED_STEPS = 3;
constexpr float TEST_FLOAT_TOLERANCE = 1e-6f;

// DPI changes are faked by sending the window the messages Windows sends when it moves to a
// monitor at 150% and back to 100%.
constexpr UINT TEST_DPI_DEFAULT = 96;
constexpr UINT TEST_DPI_HIGH = 144;
constexpr int32_t TEST_DPI_MOVE = 10;

// Input is faked by sending the window the messages Windows would send.
constexpr int32_t TEST_MOUSE_X = 30;
constexpr int32_t TEST_MOUSE_Y = 20;

// Key messages carry the key's scan code (its physical position) in lparam.
constexpr uint32_t TEST_SCAN_CODE_SHIFT = 16;
constexpr LPARAM TEST_EXTENDED_BIT = 1 << 24;
constexpr uint32_t TEST_SCAN_Q = 0x10;
constexpr uint32_t TEST_SCAN_NUMPAD_8 = 0x48;
constexpr uint32_t TEST_SCAN_CONTROL = 0x1d;
constexpr uint32_t TEST_SCAN_LEFT_SHIFT = 0x2a;
constexpr uint32_t TEST_SCAN_PAUSE = 0x45;

// Typed text, as the UTF-16 code units Windows sends: h, e acute, a tab (not text), an emoji
// (a surrogate pair) and a Chinese character; and the same as UTF-8.
constexpr wchar_t TEST_TYPED[] = { L'h', 0x00e9, L'\t', 0xd83d, 0xde00, 0x4e2d };
constexpr const char* TEST_TYPED_UTF8 = "h\xc3\xa9\xf0\x9f\x98\x80\xe4\xb8\xad";
constexpr uint32_t TEST_TYPED_FLOOD = 300;

// Window sizes asked for in and out of fullscreen.
constexpr int32_t TEST_WINDOWED_WIDTH = 300;
constexpr int32_t TEST_WINDOWED_HEIGHT = 200;
constexpr int32_t TEST_LATER_WIDTH = 320;
constexpr int32_t TEST_LATER_HEIGHT = 240;

// Frames the exclusive fullscreen test gives each change to settle.
constexpr uint32_t TEST_FULLSCREEN_FRAMES = 30;

// A virtual gamepad's raw axis values (-32768 to 32767), and what they read as.
constexpr Sint16 TEST_AXIS_FULL = 32767;
constexpr Sint16 TEST_AXIS_INSIDE_DEADZONE = 3276;
constexpr Sint16 TEST_AXIS_HALF = 16384;
constexpr float TEST_AXIS_HALF_READ = 0.375f;
constexpr float TEST_AXIS_TOLERANCE = 0.01f;
constexpr float TEST_RUMBLE_LOW = 0.5f;
constexpr float TEST_RUMBLE_HIGH = 1.0f;
constexpr float TEST_RUMBLE_SECONDS = 0.1f;
constexpr Uint16 TEST_RUMBLE_LOW_RAW = 32767;
constexpr Uint16 TEST_RUMBLE_HIGH_RAW = 65535;
constexpr uint32_t TEST_NO_GAMEPAD_INDEX = 7;

// Actions for the action tests, and stick positions below and past the press threshold.
constexpr uint32_t TEST_ACTION_JUMP = 0;
constexpr uint32_t TEST_ACTION_LEFT = 1;
constexpr uint32_t TEST_ACTION_RIGHT = 2;
constexpr float TEST_STICK_LIGHT = 0.3f;
constexpr float TEST_STICK_FAR = 0.8f;
constexpr int32_t TEST_MOUSE_MOVED_X = 5;

// What the virtual gamepad was last asked to rumble.
struct TestRumble
{
    bool called;
    Uint16 low;
    Uint16 high;
};

constexpr uint32_t MANY_SHADERS = 200;
constexpr uint32_t RGBA_BYTES_PER_PIXEL = 4;
constexpr uint32_t FRAME_BYTES = WINDOW_SIZE * WINDOW_SIZE * RGBA_BYTES_PER_PIXEL;
constexpr uint32_t SHADER_FILE_MAX = 16384;
constexpr uint8_t CHANNEL_MAX = 255;

// Pixel tests draw squares on a grid and read back the pixel at each square's center.
constexpr float SQUARE_SIZE = 16.0f;
constexpr int32_t SQUARE_CENTER = 8;

// The camera tests look at a far-away spot, so world and screen positions can't be confused.
constexpr float CAMERA_SPOT = 1000.0f;
constexpr float CAMERA_ZOOM = 2.0f;

// The fixed game resolution test: a 32x24 game in the 64x64 window scales by 2 with 8-pixel
// bars above and below.
constexpr int32_t FIXED_GAME_WIDTH = 32;
constexpr int32_t FIXED_GAME_HEIGHT = 24;
constexpr float FIXED_GAME_SCALE = 2.0f;
constexpr float FIXED_GAME_BAR = 8.0f;

// Sprite tests use a 2x1 texture, red on the left and green on the right, and its 1x2 twin,
// red on top and green below.
constexpr uint32_t RED_PIXEL = 0xff0000ff;
constexpr uint32_t GREEN_PIXEL = 0xff00ff00;
constexpr uint32_t RED_GREEN_PIXELS[] = { RED_PIXEL, GREEN_PIXEL };
constexpr float QUARTER_TURN = 1.57079632679f;
constexpr float HALF_TURN = 3.14159265359f;

// Blend tests draw over a mid-grey background. A channel may be off by this much from rounding.
constexpr float BLEND_GREY = 0.5f;
constexpr int32_t BLEND_TOLERANCE = 2;
constexpr float CHANNEL_SCALE = 255.0f;
constexpr float ROUND_UP = 0.5f;
constexpr uint32_t RGB_CHANNELS = 3;

// Smooth texture tests: red next to see-through white (straight filtering would show a pale
// fringe), and a 1-texel black and white checkerboard (mipmaps average it to grey when small).
constexpr uint32_t CLEAR_WHITE_PIXEL = 0x00ffffff;
constexpr uint32_t RED_CLEAR_PIXELS[] = { RED_PIXEL, CLEAR_WHITE_PIXEL };
constexpr int32_t CHECKER_SIZE = 64;
constexpr uint32_t BLACK_PIXEL = 0xff000000;
constexpr uint32_t WHITE_OPAQUE_PIXEL = 0xffffffff;
constexpr int32_t CHECKER_DRAWN_SIZE = 8;
constexpr uint8_t MIDDLE_LOW = 96;
constexpr uint8_t MIDDLE_HIGH = 160;
constexpr uint8_t FRINGE_LIMIT = 8;

// FIT test: a 48x24 game in the 64x64 window scales by 4/3 (INTEGER would use 1).
constexpr int32_t FIT_GAME_WIDTH = 48;
constexpr int32_t FIT_GAME_HEIGHT = 24;
constexpr float FIT_SCALE = 64.0f / 48.0f;
constexpr float FIT_BAR = (64.0f - 24.0f * (64.0f / 48.0f)) / 2.0f;

// Render target tests use a target two squares wide and tall.
constexpr int32_t TARGET_SIZE = 32;

// Every shader the game ships must load. build.bat compiles them; a compile error stops the build.
constexpr const char* SHIPPED_SHADERS[] = {
    "resources/shaders/shimmer.cso",
    "resources/shaders/round_mask.cso",
};

// The test shaders' sources are in tools/test-shaders; build.bat compiles them here.
constexpr const char* RED_SHADER = "obj/test-shaders/red.cso";
constexpr const char* PARAMETER_SHADER = "obj/test-shaders/parameter.cso";
constexpr const char* SWIZZLE_SHADER = "obj/test-shaders/swizzle.cso";
constexpr const char* MASK_SHADER = "obj/test-shaders/mask.cso";
constexpr const char* SHADER_TEXTURE_SHADER = "obj/test-shaders/shader_texture.cso";

// Mesh tests: a quad as two triangles, corners top-left, top-right, bottom-right, bottom-left.
constexpr uint16_t QUAD_INDICES[] = { 0, 1, 2, 0, 2, 3 };
constexpr uint16_t BAD_INDICES[] = { 0, 1, 2, 0, 2, 9 };

// Anti-aliasing tests: a white square turned an eighth of a turn, and how many samples to ask for.
constexpr float EIGHTH_TURN = 0.785398163f;
constexpr uint32_t ANTI_ALIASING_SAMPLES = 4;
constexpr uint32_t IMPOSSIBLE_SAMPLES = 64;
constexpr uint32_t TEST_NOTHING_DRAWN = UINT32_MAX;
constexpr int32_t RESIZED_WINDOW = 48;
constexpr uint32_t MIN_PARTIAL_PIXELS = 20;

// Texture update tests write blue over part of the red/green texture.
constexpr uint32_t BLUE_PIXEL = 0xffff0000;
constexpr uint32_t BLUE_PIXELS[] = { BLUE_PIXEL, BLUE_PIXEL };

// Gamma tests: half of white's light is 0.5 linear, which sRGB stores as about 188 of 255
// (plain blending on sRGB numbers gives 128).
constexpr uint8_t LINEAR_HALF_LOW = 180;
constexpr uint8_t LINEAR_HALF_HIGH = 195;
constexpr uint8_t SRGB_HALF = 128;
constexpr int32_t ROUNDING = 1;
constexpr uint32_t WHITE_BLACK_ACROSS[] = { 0xffffffff, 0xff000000 };

// Compressed texture tests use single 4x4 blocks built by hand. BC1: two 16-bit 5:6:5 colors
// then 2-bit indices; equal colors and all-zero indices make a solid block.
constexpr uint8_t BC1_RED_BLOCK[] = { 0x00, 0xf8, 0x00, 0xf8, 0, 0, 0, 0 };
constexpr int32_t BLOCK_PIXELS = 4;
constexpr uint32_t BC7_BLOCK_BYTES = 16;
constexpr uint32_t BC7_MODE_6_BITS = 7;
constexpr uint32_t BC7_MODE_6 = 1u << 6;
constexpr uint32_t BC7_CHANNEL_BITS = 7;
constexpr uint32_t BC7_CHANNEL_MAX = 127;
constexpr uint8_t NEARLY_ZERO = 2;

// The mask: white on the left keeps, black on the right cuts.
constexpr uint32_t WHITE_BLACK_PIXELS[] = { 0xffffffff, 0xff000000 };

// Not shader bytecode: the renderer must refuse it.
constexpr uint8_t GARBAGE_BYTECODE[] = {
    'n', 'o', 't', ' ', 'a', ' ', 's', 'h', 'a', 'd', 'e', 'r',
};

struct TestColor
{
    uint8_t red;
    uint8_t green;
    uint8_t blue;
};

struct TestRun
{
    uint32_t checks;
    uint32_t failures;
};

static void test_check(TestRun* run, bool passed, const char* description);
static RendererTextureHandle test_create_texture(RendererState* renderer);
static void test_texture_lifetime(TestRun* run, RendererState* renderer);
static void test_font_measure(TestRun* run);
static void test_arena(TestRun* run);
static void test_arena_edges(TestRun* run);
static void test_arena_random(TestRun* run);
static void test_resource_packs(TestRun* run, RendererState* renderer);
static void test_ppm_textures(TestRun* run, RendererState* renderer);
static void test_wav_parsing(TestRun* run);
static void test_resource_shaders_and_limits(TestRun* run, RendererState* renderer);
static void test_platform_lifecycle(TestRun* run, PlatformState* platform,
                                    RendererState* renderer);
static void test_fuzz_parsers(TestRun* run, RendererState* renderer, uint32_t rounds);
static void test_renderer_misuse(TestRun* run, RendererState* renderer,
                                 const PlatformState& platform);
static bool test_red_rect_shows(RendererState* renderer);
static void test_platform_misuse(TestRun* run, PlatformState* platform);
static void test_message_storm(TestRun* run, PlatformState* platform);
static void test_action_chaos(TestRun* run);
static void test_audio_voices(TestRun* run);
static AudioVoice* test_newest_voice(AudioManager* audio);
static void test_minimized_window(TestRun* run, PlatformState* platform);
static void test_platform_init_titles(TestRun* run);
static bool test_window_shows_red(const PlatformState& platform, RendererState* renderer);
static void test_renderer_leaks(TestRun* run, RendererState* renderer,
                                const PlatformState& platform);
static void test_platform_leaks(TestRun* run);
static TestResources test_measure_resources();
static bool test_resources_grew_little(const TestResources& before, const TestResources& after,
                                       const char* what, uint32_t allowed_handles);
static void test_renderer_chaos(TestRun* run, RendererState* renderer,
                                const PlatformState& platform, uint64_t seed);
static void test_chaos_run(TestRun* run, RendererState* renderer, const char* setup,
                           uint64_t seed);
static float test_random_float(uint64_t* state, float low, float high);
static RendererColor test_random_color(uint64_t* state);
static RendererRect test_random_rect(uint64_t* state);
static RendererTextureHandle test_chaos_texture(RendererState* renderer, uint64_t* state);
static bool test_write_file(const char* path, const void* data, uint64_t size);
static uint32_t test_pack_begin(uint8_t* pack, uint32_t entry_count);
static uint32_t test_pack_add(uint8_t* pack, uint32_t size, ResourceType type, const char* path,
                              const void* data, uint64_t data_size);
static uint32_t test_make_wav(uint8_t* wav, uint16_t channels, uint16_t bits, uint32_t data_bytes);
static bool test_load_pack(ResourceManager* manager, Arena* arena, RendererState* renderer,
                           const uint8_t* pack, uint32_t size);
static bool test_ppm_fails_cleanly(ResourceManager* manager, const char* text);
static uint64_t test_random(uint64_t* state);
static void test_game_updates(TestRun* run);
static void test_window_dpi(TestRun* run, const PlatformState& platform);
static void test_window_focus(TestRun* run, PlatformState* platform);
static void test_keys(TestRun* run, PlatformState* platform);
static void test_text_input(TestRun* run, PlatformState* platform);
static void test_cursor(TestRun* run, PlatformState* platform);
static void test_window_icon(TestRun* run, const PlatformState& platform);
static void test_window_modes(TestRun* run, PlatformState* platform, RendererState* renderer);
static void test_exclusive_fullscreen(TestRun* run, PlatformState* platform,
                                      RendererState* renderer);
static bool test_bring_to_front(HWND window);
static void test_fullscreen_frames(PlatformState* platform, RendererState* renderer);
static void test_gamepads(TestRun* run, PlatformState* platform);
static void test_actions(TestRun* run);
static bool SDLCALL test_virtual_rumble(void* userdata, Uint16 low, Uint16 high);
static bool test_window_covers_monitor(HWND window);
static bool test_client_size_is(HWND window, int32_t width, int32_t height);
static bool test_cursor_clip_is_window(HWND window);
static void test_send_key(HWND window, WPARAM virtual_key, uint32_t scan_code, bool extended,
                          bool down);
static bool test_only_key_down(const PlatformState& platform, PlatformKey key);
static bool test_dpi_changed(HWND window, UINT dpi, int32_t x, int32_t y, SIZE size);
static RendererShaderHandle test_create_shader(RendererState* renderer, const char* path);
static bool test_pixel_is(const uint8_t* pixels, int32_t x, int32_t y, TestColor color);
static RendererRect test_square(int32_t column, int32_t row);
static bool test_square_is(const uint8_t* pixels, int32_t column, int32_t row, TestColor color);
static void test_shader_pixels(TestRun* run, RendererState* renderer);
static void test_shader_batching(TestRun* run, RendererState* renderer);
static void test_shader_lifetime(TestRun* run, RendererState* renderer);
static void test_shipped_shaders(TestRun* run, RendererState* renderer);
static bool test_capture(RendererState* renderer, uint8_t* pixels, uint64_t capacity);
static void test_camera_drawing(TestRun* run, RendererState* renderer);
static void test_sprites(TestRun* run, RendererState* renderer);
static bool test_pixel_near(const uint8_t* pixels, int32_t x, int32_t y,
                            float red, float green, float blue);
static void test_blend_modes(TestRun* run, RendererState* renderer);
static void test_scissor(TestRun* run, RendererState* renderer);
static void test_render_targets(TestRun* run, RendererState* renderer);
static void test_smooth_textures(TestRun* run, RendererState* renderer);
static void test_shader_textures(TestRun* run, RendererState* renderer);
static void test_meshes(TestRun* run, RendererState* renderer);
static void test_shapes(TestRun* run, RendererState* renderer);
static bool test_channel_near(uint8_t value, uint8_t wanted);
static void test_texture_updates(TestRun* run, RendererState* renderer);
static void test_write_bits(uint8_t* block, uint32_t* bit, uint32_t value, uint32_t count);
static void test_bc7_solid_block(uint8_t* block, uint32_t red, uint32_t green, uint32_t blue);
static void test_compressed_textures(TestRun* run, RendererState* renderer);
static void test_fit_scaling(TestRun* run,
                             RendererState* renderer,
                             const PlatformState& platform);
// Counts partly covered pixels of a turned white square; TEST_NOTHING_DRAWN if it didn't draw.
static uint32_t test_count_partial_pixels(RendererState* renderer);
static bool test_restart_renderer(RendererState* renderer,
                                  const PlatformState& platform,
                                  uint32_t multisample_count);
static void test_anti_aliasing(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform);
static void test_gamma_correct(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform);
static void test_camera_math(TestRun* run);
static void test_fixed_game_resolution(TestRun* run,
                                       RendererState* renderer,
                                       const PlatformState& platform);

int main(int argc, char** argv)
{
    TestRun run = {};
    bool fuzz_only = argc == TEST_FUZZ_ARGUMENTS && strcmp(argv[1], "fuzz") == 0;
    bool chaos_only = argc == TEST_FUZZ_ARGUMENTS && strcmp(argv[1], "chaos") == 0;
    uint32_t long_rounds = argc == TEST_FUZZ_ARGUMENTS ? (uint32_t)strtoul(argv[2], nullptr, 10)
                                                        : 0;

    PlatformState platform = {};
    PlatformDescription platform_description = {};
    platform_description.title = "pizzabox tests";
    platform_description.width = WINDOW_SIZE;
    platform_description.height = WINDOW_SIZE;

    if (!platform_init(&platform, platform_description))
    {
        log_error("Platform initialization failed");
        return 1;
    }

    RendererState renderer = {};
    RendererDescription renderer_description = {};
    renderer_description.native_window = platform.window_handle;
    renderer_description.width = WINDOW_SIZE;
    renderer_description.height = WINDOW_SIZE;

    if (!renderer_init(&renderer, renderer_description))
    {
        log_error("Renderer initialization failed");
        platform_shutdown(&platform);
        return 1;
    }

    if (fuzz_only || chaos_only)
    {
        for (uint32_t seed = 0; chaos_only && seed < long_rounds; ++seed)
        {
            test_renderer_chaos(&run, &renderer, platform, TEST_RANDOM_SEED + seed);
        }
        if (fuzz_only)
        {
            test_fuzz_parsers(&run, &renderer, long_rounds);
        }
        renderer_shutdown(&renderer);
        platform_shutdown(&platform);
        log_output("%u checks, %u failed", run.checks, run.failures);
        return run.failures == 0 ? 0 : 1;
    }

    test_texture_lifetime(&run, &renderer);
    test_shader_pixels(&run, &renderer);
    test_shader_batching(&run, &renderer);
    test_shader_lifetime(&run, &renderer);
    test_shipped_shaders(&run, &renderer);
    test_camera_drawing(&run, &renderer);
    test_sprites(&run, &renderer);
    test_blend_modes(&run, &renderer);
    test_scissor(&run, &renderer);
    test_render_targets(&run, &renderer);
    test_smooth_textures(&run, &renderer);
    test_shader_textures(&run, &renderer);
    test_meshes(&run, &renderer);
    test_shapes(&run, &renderer);
    test_texture_updates(&run, &renderer);
    test_compressed_textures(&run, &renderer);
    test_camera_math(&run);
    test_fixed_game_resolution(&run, &renderer, platform);
    test_fit_scaling(&run, &renderer, platform);
    test_anti_aliasing(&run, &renderer, platform);
    test_gamma_correct(&run, &renderer, platform);
    test_renderer_misuse(&run, &renderer, platform);
    test_renderer_chaos(&run, &renderer, platform, TEST_RANDOM_SEED);
    test_renderer_leaks(&run, &renderer, platform);
    test_font_measure(&run);
    test_arena(&run);
    test_arena_edges(&run);
    test_arena_random(&run);
    test_resource_packs(&run, &renderer);
    test_ppm_textures(&run, &renderer);
    test_wav_parsing(&run);
    test_resource_shaders_and_limits(&run, &renderer);
    test_audio_voices(&run);
    test_fuzz_parsers(&run, &renderer, TEST_FUZZ_ROUNDS);

    test_game_updates(&run);
    test_window_dpi(&run, platform);
    test_window_focus(&run, &platform);
    test_keys(&run, &platform);
    test_text_input(&run, &platform);
    test_cursor(&run, &platform);
    test_window_icon(&run, platform);
    test_window_modes(&run, &platform, &renderer);
    test_exclusive_fullscreen(&run, &platform, &renderer);
    test_minimized_window(&run, &platform);
    test_platform_misuse(&run, &platform);
    test_message_storm(&run, &platform);
    test_platform_lifecycle(&run, &platform, &renderer);
    test_action_chaos(&run);
    test_gamepads(&run, &platform);
    test_actions(&run);

    renderer_shutdown(&renderer);
    platform_shutdown(&platform);
    test_platform_init_titles(&run);
    test_platform_leaks(&run);

    log_output("%u checks, %u failed", run.checks, run.failures);
    return run.failures == 0 ? 0 : 1;
}

static void test_check(TestRun* run, bool passed, const char* description)
{
    run->checks += 1;
    if (!passed)
    {
        run->failures += 1;
        log_error("FAILED: %s", description);
    }
}

static RendererTextureHandle test_create_texture(RendererState* renderer)
{
    RendererTextureDescription description = {};
    description.width = 1;
    description.height = 1;
    description.pixels = &TEST_PIXEL;
    return renderer_create_texture(renderer, description);
}

static void test_texture_lifetime(TestRun* run, RendererState* renderer)
{
    RendererRect rect = { 0.0f, 0.0f, 1.0f, 1.0f };

    RendererTextureHandle first = test_create_texture(renderer);
    test_check(run, first.value != 0, "a texture can be created");

    // Destroying mid-frame must flush the quads that still use it.
    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_texture(renderer, first, rect);
    renderer_destroy_texture(renderer, first);
    renderer_draw_texture(renderer, first, rect);
    renderer_end_frame(renderer);

    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "drawing a destroyed texture adds no quad");

    RendererTextureHandle second = test_create_texture(renderer);
    test_check(run, second.value != 0, "a texture can be created after a destroy");
    test_check(run, second.value != first.value &&
                    (second.value & TEST_HANDLE_SLOT_MASK) ==
                        (first.value & TEST_HANDLE_SLOT_MASK),
               "a reused slot gets a new handle");

    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_texture(renderer, first, rect);
    renderer_draw_texture(renderer, second, rect);
    renderer_end_frame(renderer);

    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "a stale handle does not draw the slot's new texture");

    renderer_destroy_texture(renderer, first);
    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_texture(renderer, second, rect);
    renderer_end_frame(renderer);

    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "destroying a stale handle leaves the new texture alone");
    renderer_destroy_texture(renderer, second);

    // Creating and destroying far more textures than the table holds must not run out.
    bool all_created = true;
    for (uint32_t index = 0; index < MANY_TEXTURES; ++index)
    {
        RendererTextureHandle texture = test_create_texture(renderer);
        all_created = all_created && texture.value != 0;
        renderer_destroy_texture(renderer, texture);
    }
    test_check(run, all_created, "destroyed textures free their slots");

    RendererTextureHandle none = {};
    renderer_destroy_texture(renderer, none);
    test_check(run, true, "destroying handle 0 is ignored");
}

static void test_font_measure(TestRun* run)
{
    test_check(run, font_measure_text("", FONT_SCALE) == 0.0f, "empty text has no width");
    test_check(run, font_measure_text("A", FONT_SCALE) == 5.0f * FONT_SCALE,
               "one glyph is 5 pixels wide");
    test_check(run, font_measure_text("AB", FONT_SCALE) == 11.0f * FONT_SCALE,
               "two glyphs are 5 + 1 + 5 pixels wide");
    test_check(run, font_measure_text("AB\nA", FONT_SCALE) == 11.0f * FONT_SCALE,
               "the widest line sets the width");
}

static void test_arena(TestRun* run)
{
    Arena arena = {};
    test_check(run, arena_init(&arena, TEST_ARENA_SIZE, "test"), "an arena can be created");

    uint8_t* first = (uint8_t*)arena_alloc(&arena, 1, 1, "test");
    uint8_t* aligned = (uint8_t*)arena_alloc(&arena, 1, TEST_ALIGNMENT, "test");
    test_check(run, first != nullptr && aligned != nullptr, "small allocations succeed");
    test_check(run, ((uintptr_t)aligned % TEST_ALIGNMENT) == 0, "allocations are aligned");

    log_info("The next error is expected: the test overflows an arena on purpose");
    void* too_big = arena_alloc(&arena, TEST_ARENA_SIZE, 1, "test");
    test_check(run, too_big == nullptr, "an allocation larger than the arena fails");

    arena_reset(&arena);
    test_check(run, arena_get_remaining(arena) == TEST_ARENA_SIZE, "reset frees everything");
    arena_shutdown(&arena);
}

// Sizes and alignments at the limits, failed allocations changing nothing, zeroing after reset,
// tag records, and an arena that couldn't be created or was shut down.
static void test_arena_edges(TestRun* run)
{
    Arena arena = {};
    if (!arena_init(&arena, TEST_ARENA_SIZE, "edges"))
    {
        test_check(run, false, "an arena for the edge tests can be created");
        return;
    }

    log_info("The next 5 errors are expected: the test asks the arena for impossible blocks");
    test_check(run, arena_alloc(&arena, UINT64_MAX, 1, "edges") == nullptr,
               "a size of UINT64_MAX fails instead of wrapping");
    test_check(run, arena_alloc(&arena, UINT64_MAX - 8, TEST_ALIGNMENT, "edges") == nullptr,
               "a size that wraps once aligned fails");
    test_check(run, arena_alloc(&arena, 1, 0, "edges") == nullptr, "alignment 0 is refused");
    test_check(run, arena_alloc(&arena, 1, 3, "edges") == nullptr,
               "an alignment that is not a power of two is refused");
    test_check(run, arena_alloc(&arena, 1, 1ull << 63, "edges") == nullptr,
               "an alignment past the address space fails");
    test_check(run, arena.used == 0 && arena.tag_count == 0, "failed allocations change nothing");

    uint8_t* empty = (uint8_t*)arena_alloc(&arena, 0, 1, "edges");
    test_check(run, empty != nullptr && arena.used == 0,
               "a size of 0 gives a pointer and no bytes");

    uint8_t* page = (uint8_t*)arena_alloc(&arena, 1, TEST_ARENA_PAGE_ALIGNMENT, "edges");
    test_check(run, page != nullptr && ((uintptr_t)page % TEST_ARENA_PAGE_ALIGNMENT) == 0,
               "a page alignment is honored");

    // Rewinding to a mark forgets what came after it; a mark past the position is ignored.
    arena_reset(&arena);
    arena_alloc(&arena, 100, 1, "kept");
    uint64_t mark = arena_get_mark(arena);
    uint8_t* dropped = (uint8_t*)arena_alloc(&arena, 200, 1, "dropped");
    arena_rewind(&arena, mark);
    uint8_t* reused = (uint8_t*)arena_alloc(&arena, 200, 1, "dropped");
    test_check(run, mark == 100 && dropped == reused && arena.used == 300,
               "rewinding to a mark reuses the memory after it");
    arena_rewind(&arena, arena.used + 1000);
    test_check(run, arena.used == 300, "a mark past the current position is ignored");
    test_check(run, arena.tag_stats[1].bytes == 400 && arena.tag_stats[1].count == 2,
               "tag records still count rewound bytes");

    arena_reset(&arena);
    uint8_t* whole = (uint8_t*)arena_alloc(&arena, TEST_ARENA_SIZE, 1, "edges");
    test_check(run, whole != nullptr && arena_get_remaining(arena) == 0,
               "the whole arena can be taken in one block");
    if (whole)
    {
        memset(whole, 0xab, TEST_ARENA_SIZE);
    }
    log_info("The next error is expected: the arena is full");
    test_check(run, arena_alloc(&arena, 1, 1, "edges") == nullptr, "a full arena gives nothing");

    arena_reset(&arena);
    uint8_t* again = (uint8_t*)arena_alloc(&arena, TEST_ARENA_SIZE, 1, "edges");
    bool zeroed = again != nullptr;
    for (uint64_t index = 0; zeroed && index < TEST_ARENA_SIZE; ++index)
    {
        zeroed = again[index] == 0;
    }
    test_check(run, zeroed, "memory reused after a reset comes back zeroed");
    test_check(run, arena.high_water_mark == TEST_ARENA_SIZE,
               "the high-water mark keeps the most ever used");

    arena_reset(&arena);
    char first_tag[] = "same";
    char second_tag[] = "same";
    arena_alloc(&arena, 10, 1, first_tag);
    arena_alloc(&arena, 20, 1, second_tag);
    arena_alloc(&arena, 5, 1, nullptr);
    test_check(run, arena.tag_count == 2 && arena.tag_stats[0].bytes == 30 &&
                    arena.tag_stats[0].count == 2,
               "allocations with equal tag text add up under one tag");
    test_check(run, strcmp(arena.tag_stats[1].tag, "untagged") == 0,
               "a missing tag is recorded as untagged");

    const char* tags[TEST_ARENA_EXTRA_TAGS];
    char tag_text[TEST_ARENA_EXTRA_TAGS][8];
    for (uint32_t index = 0; index < TEST_ARENA_EXTRA_TAGS; ++index)
    {
        snprintf(tag_text[index], sizeof(tag_text[index]), "t%u", index);
        tags[index] = tag_text[index];
        arena_alloc(&arena, 1, 1, tags[index]);
    }
    test_check(run, arena.tag_count == ARENA_MAX_TAGS, "tags past the limit are not recorded");
    arena_shutdown(&arena);

    test_check(run, arena.base == nullptr && arena.capacity == 0, "shutdown clears the arena");
    arena_shutdown(&arena);
    test_check(run, true, "shutting down twice is harmless");
    log_info("The next 2 errors are expected: the arena is shut down, then too big to create");
    test_check(run, arena_alloc(&arena, 1, 1, "edges") == nullptr,
               "a shut-down arena gives nothing");

    Arena impossible = {};
    bool created = arena_init(&impossible, TEST_ARENA_IMPOSSIBLE_SIZE, "impossible");
    test_check(run, !created && impossible.capacity == 0 &&
                    arena_alloc(&impossible, 1, 1, "edges") == nullptr,
               "an arena that couldn't be created can't be allocated from");
}

// Many random blocks per round, each filled with its own byte; afterwards every block must still
// hold only its byte (no overlap), be aligned and lie inside the arena.
static void test_arena_random(TestRun* run)
{
    Arena arena = {};
    if (!arena_init(&arena, TEST_ARENA_RANDOM_SIZE, "random"))
    {
        test_check(run, false, "an arena for the random test can be created");
        return;
    }

    uint64_t state = TEST_RANDOM_SEED;
    uint8_t* blocks[TEST_ARENA_RANDOM_BLOCKS];
    uint32_t sizes[TEST_ARENA_RANDOM_BLOCKS];
    bool all_good = true;
    for (uint32_t round = 0; round < TEST_ARENA_RANDOM_ROUNDS; ++round)
    {
        arena_reset(&arena);
        for (uint32_t index = 0; index < TEST_ARENA_RANDOM_BLOCKS; ++index)
        {
            sizes[index] = (uint32_t)(test_random(&state) % TEST_ARENA_MAX_BLOCK);
            uint64_t alignment = 1ull << (test_random(&state) % TEST_ARENA_MAX_ALIGNMENT_SHIFT);
            blocks[index] = (uint8_t*)arena_alloc(&arena, sizes[index], alignment, "random");
            bool inside = blocks[index] != nullptr && blocks[index] >= arena.base &&
                          blocks[index] + sizes[index] <= arena.base + arena.capacity;
            all_good = all_good && inside && ((uintptr_t)blocks[index] % alignment) == 0;
            if (blocks[index])
            {
                memset(blocks[index], (int)(index & 0xff), sizes[index]);
            }
        }

        for (uint32_t index = 0; index < TEST_ARENA_RANDOM_BLOCKS && all_good; ++index)
        {
            for (uint32_t byte = 0; byte < sizes[index]; ++byte)
            {
                all_good = all_good && blocks[index][byte] == (uint8_t)(index & 0xff);
            }
        }
    }

    test_check(run, all_good, "random blocks are aligned, inside the arena and never overlap");
    test_check(run, arena.tag_count == 1 && arena.tag_stats[0].count == TEST_ARENA_RANDOM_BLOCKS,
               "the tag counts each block of the last round");
    arena_shutdown(&arena);
}

// xorshift64*: a fixed seed gives the same "random" numbers every run.
static uint64_t test_random(uint64_t* state)
{
    *state ^= *state >> 12;
    *state ^= *state << 25;
    *state ^= *state >> 27;
    return *state * 0x2545f4914f6cdd1dull;
}

// Packs: a good one loads and is found; broken ones (sizes past the file, truncated, too many
// entries, bad paths, wrong magic) are refused and give back every byte they took.
static void test_resource_packs(TestRun* run, RendererState* renderer)
{
    CreateDirectoryW(L"" TEST_RESOURCE_FOLDER, nullptr);
    Arena arena = {};
    if (!arena_init(&arena, TEST_RESOURCE_ARENA_SIZE, "resources"))
    {
        test_check(run, false, "an arena for the resource tests can be created");
        return;
    }

    static ResourceManager manager = {};
    uint8_t wav[TEST_FILE_CAPACITY];
    uint32_t wav_size = test_make_wav(wav, 1, 16, TEST_WAV_SAMPLE_BYTES);
    uint8_t pack[TEST_FILE_CAPACITY];
    uint32_t size = test_pack_begin(pack, 2);
    size = test_pack_add(pack, size, ResourceType::TEXTURE, TEST_PACK_TEXTURE, TEST_TWO_PIXEL_PPM,
                         strlen(TEST_TWO_PIXEL_PPM));
    size = test_pack_add(pack, size, ResourceType::AUDIO, TEST_PACK_SOUND, wav, wav_size);

    bool loaded = test_load_pack(&manager, &arena, renderer, pack, size);
    test_check(run, loaded && manager.entry_count == 2, "a good pack loads every entry");
    uint64_t used = arena.used;
    RendererTextureHandle texture = resource_manager_load_texture(&manager, TEST_PACK_TEXTURE);
    test_check(run, texture.value != 0 && arena.used == used,
               "a packed texture loads and its decoded pixels don't stay in the arena");
    test_check(run, resource_manager_load_texture(&manager, TEST_PACK_TEXTURE).value ==
                    texture.value,
               "loading a texture twice gives the same one");
    const uint8_t* sound = nullptr;
    uint64_t sound_size = 0;
    test_check(run, resource_manager_load_audio(&manager, TEST_PACK_SOUND, &sound, &sound_size) &&
                    sound_size == wav_size && memcmp(sound, wav, wav_size) == 0,
               "a packed sound comes back byte for byte");
    renderer_destroy_texture(renderer, texture);

    log_info("The next errors and warnings are expected: the tests load broken packs");
    uint8_t broken[TEST_FILE_CAPACITY];
    memcpy(broken, pack, size);
    memcpy(broken + TEST_PACK_HEADER_SIZE + TEST_PACK_ENTRY_SIZE_OFFSET, &TEST_HUGE_DATA_SIZE,
           sizeof(TEST_HUGE_DATA_SIZE));
    test_check(run, !test_load_pack(&manager, &arena, renderer, broken, size) && arena.used == 0,
               "an entry claiming more bytes than the file has is refused and takes nothing");

    test_check(run, !test_load_pack(&manager, &arena, renderer, pack, size - 10) &&
                    arena.used == 0 && manager.entry_count == 0,
               "a truncated pack is refused and gives back what its first entries took");

    memcpy(broken, pack, size);
    uint32_t too_many = PAK_MAX_ENTRIES + 1;
    memcpy(broken + 8, &too_many, sizeof(too_many));
    test_check(run, !test_load_pack(&manager, &arena, renderer, broken, size) && arena.used == 0,
               "a pack with too many entries is refused");

    memcpy(broken, pack, size);
    uint32_t bad_length = 0;
    memcpy(broken + TEST_PACK_HEADER_SIZE + 4, &bad_length, sizeof(bad_length));
    test_check(run, !test_load_pack(&manager, &arena, renderer, broken, size) && arena.used == 0,
               "a pack entry with an empty path is refused");
    bad_length = PAK_MAX_PATH_LENGTH;
    memcpy(broken + TEST_PACK_HEADER_SIZE + 4, &bad_length, sizeof(bad_length));
    test_check(run, !test_load_pack(&manager, &arena, renderer, broken, size) && arena.used == 0,
               "a pack entry with too long a path is refused");

    memcpy(broken, pack, size);
    broken[0] ^= 0xff;
    test_check(run, !test_load_pack(&manager, &arena, renderer, broken, size) && arena.used == 0,
               "a file that isn't a pack is refused");
    memcpy(broken, pack, size);
    broken[4] += 1;
    test_check(run, !test_load_pack(&manager, &arena, renderer, broken, size) && arena.used == 0,
               "a pack of another version is refused");
    test_check(run, !test_load_pack(&manager, &arena, renderer, pack, 5) && arena.used == 0,
               "a pack too short for its header is refused");
    test_check(run, !test_load_pack(&manager, &arena, renderer, pack, 0) && arena.used == 0,
               "an empty pack is refused");
    arena_shutdown(&arena);
}

// PPM textures from loose files: comments and any maxval are read; broken or oversized ones fail
// without keeping memory; a path too long to cache is refused before loading.
static void test_ppm_textures(TestRun* run, RendererState* renderer)
{
    Arena arena = {};
    if (!arena_init(&arena, TEST_RESOURCE_ARENA_SIZE, "ppm"))
    {
        test_check(run, false, "an arena for the PPM tests can be created");
        return;
    }

    static ResourceManager manager = {};
    resource_manager_init(&manager, &arena, renderer, TEST_MISSING_PACK);
    test_write_file(TEST_PPM_PATH, TEST_TWO_PIXEL_PPM, strlen(TEST_TWO_PIXEL_PPM));
    RendererTextureHandle texture = resource_manager_load_texture(&manager, TEST_PPM_PATH);
    test_check(run, texture.value != 0 && arena.used == 0,
               "a loose PPM loads and keeps nothing in the arena");

    std::array<uint8_t, FRAME_BYTES> pixels = {};
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    RendererRect rect = { 0.0f, 0.0f, TEST_PPM_RECT_SIZE, TEST_PPM_RECT_SIZE / 2.0f };
    renderer_draw_texture(renderer, texture, rect);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_pixel_is(pixels.data(), TEST_PPM_LEFT_PIXEL, 1,
                                              TestColor{ CHANNEL_MAX, 0, 0 }) &&
                    test_pixel_is(pixels.data(), TEST_PPM_RIGHT_PIXEL, 1,
                                  TestColor{ 0, CHANNEL_MAX, 0 }),
               "a PPM with maxval 15 and a comment decodes to full red and green");
    renderer_destroy_texture(renderer, texture);

    log_info("The next errors are expected: the tests load broken PPM files");
    test_check(run, test_ppm_fails_cleanly(&manager, "P6 1 1 255 abc"), "binary PPM is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 0 1 255"), "a width of 0 is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 16385 1 255 0 0 0"),
               "a texture past 16384 pixels is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 1 1 99999999999 0 0 0"),
               "a number too big to hold is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 1 1 70000 0 0 0"),
               "a maxval past 65535 is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 1 1 255 300 0 0"),
               "a value past maxval is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 2 2 255 1 2 3 4 5 6"),
               "too few pixels is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 1 1 255 1 2 x"),
               "a pixel that isn't a number is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P3 # only a comment"),
               "a header cut off by a comment is refused");
    test_check(run, test_ppm_fails_cleanly(&manager, "P"), "a one-byte file is refused");

    // A real, good file at a path too long to cache: refused for its path alone.
    char long_path[TEST_LONG_PATH_LENGTH + 1];
    int prefix = snprintf(long_path, sizeof(long_path), "%s/", TEST_RESOURCE_FOLDER);
    memset(long_path + prefix, 'a', TEST_LONG_PATH_LENGTH - (uint32_t)prefix - 4);
    memcpy(long_path + TEST_LONG_PATH_LENGTH - 4, ".ppm", 5);
    test_write_file(long_path, TEST_TWO_PIXEL_PPM, strlen(TEST_TWO_PIXEL_PPM));
    test_check(run, resource_manager_load_texture(&manager, long_path).value == 0 &&
                    manager.texture_count == 1 && arena.used == 0,
               "a good file at a path too long to cache is refused");
    test_check(run, resource_manager_load_texture(&manager, TEST_MISSING_PACK).value == 0 &&
                    arena.used == 0,
               "a missing file fails and keeps nothing");
    arena_shutdown(&arena);
}

// Shaders load from loose files and packs (a new shader each call, nothing kept in the arena);
// the texture table refuses its 65th texture.
static void test_resource_shaders_and_limits(TestRun* run, RendererState* renderer)
{
    Arena arena = {};
    if (!arena_init(&arena, TEST_RESOURCE_ARENA_SIZE, "shaders"))
    {
        test_check(run, false, "an arena for the shader tests can be created");
        return;
    }

    static ResourceManager manager = {};
    resource_manager_init(&manager, &arena, renderer, TEST_MISSING_PACK);
    RendererShaderHandle first = resource_manager_load_shader(&manager, TEST_SHIPPED_SHADER);
    RendererShaderHandle second = resource_manager_load_shader(&manager, TEST_SHIPPED_SHADER);
    test_check(run, first.value != 0 && second.value != 0 && first.value != second.value &&
                    arena.used == 0,
               "a loose shader loads, each call makes a new one, and nothing stays in the arena");
    renderer_destroy_shader(renderer, first);
    renderer_destroy_shader(renderer, second);

    static uint8_t bytecode[SHADER_FILE_MAX];
    static uint8_t pack[SHADER_FILE_MAX + TEST_FILE_CAPACITY];
    FILE* file = file_open(TEST_SHIPPED_SHADER, "rb");
    uint64_t bytecode_size = file ? fread(bytecode, 1, sizeof(bytecode), file) : 0;
    if (file)
    {
        fclose(file);
    }
    uint32_t size = test_pack_begin(pack, 1);
    size = test_pack_add(pack, size, ResourceType::SHADER, TEST_PACK_SHADER, bytecode,
                         bytecode_size);
    bool loaded = test_load_pack(&manager, &arena, renderer, pack, size);
    uint64_t used = arena.used;
    RendererShaderHandle packed = resource_manager_load_shader(&manager, TEST_PACK_SHADER);
    test_check(run, bytecode_size > 0 && loaded && packed.value != 0 && arena.used == used,
               "a packed shader loads");
    renderer_destroy_shader(renderer, packed);

    arena_reset(&arena);
    resource_manager_init(&manager, &arena, renderer, TEST_MISSING_PACK);
    bool all_loaded = true;
    RendererTextureHandle textures[RESOURCE_MAX_TEXTURES] = {};
    char path[PAK_MAX_PATH_LENGTH];
    for (uint32_t index = 0; index < RESOURCE_MAX_TEXTURES; ++index)
    {
        snprintf(path, sizeof(path), "%s/table%u.ppm", TEST_RESOURCE_FOLDER, index);
        test_write_file(path, TEST_TWO_PIXEL_PPM, strlen(TEST_TWO_PIXEL_PPM));
        textures[index] = resource_manager_load_texture(&manager, path);
        all_loaded = all_loaded && textures[index].value != 0;
    }
    log_info("The next error is expected: the test overfills the texture table");
    snprintf(path, sizeof(path), "%s/table%u.ppm", TEST_RESOURCE_FOLDER, RESOURCE_MAX_TEXTURES);
    test_write_file(path, TEST_TWO_PIXEL_PPM, strlen(TEST_TWO_PIXEL_PPM));
    test_check(run, all_loaded && resource_manager_load_texture(&manager, path).value == 0,
               "the texture table holds 64 textures and refuses the next");
    for (RendererTextureHandle texture : textures)
    {
        renderer_destroy_texture(renderer, texture);
    }
    arena_shutdown(&arena);
}

// WAV headers: the formats XAudio2 plays are accepted; the rest, and broken chunk walks, are
// refused and leave the sound empty.
static void test_wav_parsing(TestRun* run)
{
    uint8_t wav[TEST_FILE_CAPACITY];
    AudioSound sound = {};
    uint32_t size = test_make_wav(wav, 2, 16, TEST_WAV_SAMPLE_BYTES);
    test_check(run, audio_load_wav(&sound, wav, size) && sound.channels == 2 &&
                    sound.bits_per_sample == 16 && sound.samples_per_second == TEST_WAV_RATE &&
                    sound.sample_data == wav + TEST_WAV_HEADER_SIZE &&
                    sound.sample_data_size == TEST_WAV_SAMPLE_BYTES,
               "a 16-bit stereo WAV is read");
    size = test_make_wav(wav, 1, 24, 3 * 8);
    test_check(run, audio_load_wav(&sound, wav, size), "a 24-bit mono WAV is read");

    log_info("The next errors are expected: the tests read broken WAV files");
    size = test_make_wav(wav, 1, 12, TEST_WAV_SAMPLE_BYTES);
    test_check(run, !audio_load_wav(&sound, wav, size) && sound.sample_data == nullptr,
               "12-bit samples are refused and the sound is left empty");
    size = test_make_wav(wav, 0, 16, TEST_WAV_SAMPLE_BYTES);
    test_check(run, !audio_load_wav(&sound, wav, size), "0 channels are refused");
    size = test_make_wav(wav, 1, 16, TEST_WAV_SAMPLE_BYTES);
    memset(wav + TEST_WAV_RATE_OFFSET, 0, 4);
    test_check(run, !audio_load_wav(&sound, wav, size), "a rate of 0 is refused");
    size = test_make_wav(wav, 2, 16, TEST_WAV_SAMPLE_BYTES + 2);
    test_check(run, !audio_load_wav(&sound, wav, size),
               "data that isn't whole sample frames is refused");
    size = test_make_wav(wav, 1, 16, 0);
    test_check(run, !audio_load_wav(&sound, wav, size), "a WAV with no samples is refused");
    size = test_make_wav(wav, 1, 16, TEST_WAV_SAMPLE_BYTES);
    wav[TEST_WAV_FORMAT_OFFSET] = (uint8_t)(TEST_WAV_EXTENSIBLE & 0xff);
    wav[TEST_WAV_FORMAT_OFFSET + 1] = (uint8_t)(TEST_WAV_EXTENSIBLE >> 8);
    test_check(run, !audio_load_wav(&sound, wav, size), "a non-PCM format is refused");
    size = test_make_wav(wav, 1, 16, TEST_WAV_SAMPLE_BYTES);
    uint32_t past_end = TEST_WAV_SAMPLE_BYTES + 1000;
    memcpy(wav + TEST_WAV_DATA_SIZE_OFFSET, &past_end, sizeof(past_end));
    test_check(run, !audio_load_wav(&sound, wav, size),
               "a chunk running past the end is refused");
    size = test_make_wav(wav, 1, 16, TEST_WAV_SAMPLE_BYTES);
    test_check(run, !audio_load_wav(&sound, wav, TEST_WAV_HEADER_SIZE - 1),
               "a file shorter than a WAV header is refused");
    memcpy(wav + 12, "junk", 4);
    test_check(run, !audio_load_wav(&sound, wav, size), "a WAV without a format chunk is refused");
}

// Voices: when all are busy the oldest one-shot is cut off and the new sound starts at once
// (alone on its voice); 16 loops leave no voice; a sound in another format gets a voice of its
// format.
static void test_audio_voices(TestRun* run)
{
    AudioManager audio = {};
    if (!audio_init(&audio))
    {
        log_info("No audio device: the voice tests are skipped");
        audio_shutdown(&audio);
        return;
    }

    static uint8_t wav[TEST_WAV_HEADER_SIZE + TEST_SOUND_BYTES];
    test_make_wav(wav, 1, 16, TEST_SOUND_BYTES);
    memcpy(wav + TEST_WAV_RATE_OFFSET, &TEST_SOUND_RATE, sizeof(TEST_SOUND_RATE));
    AudioSound sound = {};
    bool loaded = audio_load_wav(&sound, wav, sizeof(wav));

    bool all_played = loaded;
    for (uint32_t index = 0; index < AUDIO_MAX_VOICES; ++index)
    {
        all_played = all_played && audio_play_sound(&audio, sound, false);
    }
    Sleep(TEST_SOUND_SETTLE_MILLISECONDS);
    AudioVoice* oldest = &audio.voices[0];
    for (AudioVoice& voice : audio.voices)
    {
        oldest = voice.play_order < oldest->play_order ? &voice : oldest;
    }
    bool replaced = audio_play_sound(&audio, sound, false);
    AudioVoice* newest = test_newest_voice(&audio);
    XAUDIO2_VOICE_STATE voice_state = {};
    newest->voice->GetState(&voice_state, 0);
    test_check(run, all_played && replaced && newest == oldest &&
                    voice_state.BuffersQueued == 1 && voice_state.SamplesPlayed == 0,
               "with every voice busy, a new sound cuts off the oldest and starts alone");

    uint8_t other[TEST_FILE_CAPACITY];
    uint32_t other_size = test_make_wav(other, 2, 8, TEST_WAV_SAMPLE_BYTES);
    AudioSound other_sound = {};
    bool other_played = audio_load_wav(&other_sound, other, other_size) &&
                        audio_play_sound(&audio, other_sound, false);
    newest = test_newest_voice(&audio);
    test_check(run, other_played && newest->channels == 2 && newest->bits_per_sample == 8,
               "a sound in another format gets a voice of its format");

    for (uint32_t index = 0; index < AUDIO_MAX_VOICES; ++index)
    {
        audio_play_sound(&audio, sound, true);
    }
    log_info("The next 2 errors are expected: every voice loops, then the sound is empty");
    test_check(run, !audio_play_sound(&audio, sound, false),
               "with every voice looping, a new sound is refused");
    bool loops_kept = true;
    for (AudioVoice& voice : audio.voices)
    {
        XAUDIO2_VOICE_STATE loop_state = {};
        voice.voice->GetState(&loop_state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        loops_kept = loops_kept && voice.looping && loop_state.BuffersQueued == 1;
    }
    test_check(run, loops_kept, "the refused sound left every loop playing");
    test_check(run, !audio_play_sound(&audio, AudioSound{}, false), "an empty sound is refused");
    audio_shutdown(&audio);
}

// The voice that played last.
static AudioVoice* test_newest_voice(AudioManager* audio)
{
    AudioVoice* newest = &audio->voices[0];
    for (AudioVoice& voice : audio->voices)
    {
        if (voice.play_order > newest->play_order)
        {
            newest = &voice;
        }
    }
    return newest;
}

// Random damage to a good pack, PPM and WAV: flipped bytes, extreme numbers, cut-off ends. Nothing
// may crash (run under AddressSanitizer for memory errors), and a refused pack keeps no memory.
static void test_fuzz_parsers(TestRun* run, RendererState* renderer, uint32_t rounds)
{
    Arena arena = {};
    if (!arena_init(&arena, TEST_RESOURCE_ARENA_SIZE, "fuzz"))
    {
        test_check(run, false, "an arena for the fuzz test can be created");
        return;
    }

    static ResourceManager manager = {};
    uint8_t wav[TEST_FILE_CAPACITY];
    uint32_t wav_size = test_make_wav(wav, 2, 16, TEST_WAV_SAMPLE_BYTES);
    uint8_t pack[TEST_FILE_CAPACITY];
    uint32_t pack_size = test_pack_begin(pack, 2);
    pack_size = test_pack_add(pack, pack_size, ResourceType::TEXTURE, TEST_PACK_TEXTURE,
                              TEST_TWO_PIXEL_PPM, strlen(TEST_TWO_PIXEL_PPM));
    pack_size = test_pack_add(pack, pack_size, ResourceType::AUDIO, TEST_PACK_SOUND, wav,
                              wav_size);

    log_info("Logging is off during the fuzz test: it makes thousands of expected errors");
    log_set_quiet(true);
    uint64_t state = TEST_RANDOM_SEED;
    uint8_t damaged[TEST_FILE_CAPACITY];
    bool memory_kept_tidy = true;
    uint32_t packs_loaded = 0;
    uint32_t sounds_read = 0;
    for (uint32_t round = 0; round < rounds; ++round)
    {
        const uint8_t* original = round % 3 == 0 ? pack
                                  : round % 3 == 1 ? wav
                                                   : (const uint8_t*)TEST_TWO_PIXEL_PPM;
        uint32_t size = round % 3 == 0 ? pack_size
                        : round % 3 == 1 ? wav_size
                                         : (uint32_t)strlen(TEST_TWO_PIXEL_PPM);
        memcpy(damaged, original, size);
        uint32_t damage = 1 + (uint32_t)(test_random(&state) % TEST_FUZZ_MAX_DAMAGE);
        for (uint32_t hit = 0; hit < damage; ++hit)
        {
            uint32_t at = (uint32_t)(test_random(&state) % size);
            uint32_t kind = (uint32_t)(test_random(&state) % 4);
            if (kind == 0)
            {
                damaged[at] = (uint8_t)test_random(&state);
            }
            else if (kind == 1 && at + 4 <= size)
            {
                memset(damaged + at, 0xff, 4);
            }
            else if (kind == 2)
            {
                damaged[at] = (uint8_t)('0' + test_random(&state) % 10);
            }
            else
            {
                size = at + 1;
            }
        }

        if (round % 3 == 0)
        {
            arena_reset(&arena);
            bool loaded = test_load_pack(&manager, &arena, renderer, damaged, size);
            packs_loaded += loaded ? 1 : 0;
            memory_kept_tidy = memory_kept_tidy && (loaded || arena.used == 0) &&
                               arena.used <= size;
        }
        else if (round % 3 == 1)
        {
            AudioSound sound = {};
            sounds_read += audio_load_wav(&sound, damaged, size) ? 1 : 0;
            bool inside = !sound.sample_data ||
                          (sound.sample_data >= damaged &&
                           sound.sample_data + sound.sample_data_size <= damaged + size);
            memory_kept_tidy = memory_kept_tidy && inside;
        }
        else
        {
            arena_reset(&arena);
            resource_manager_init(&manager, &arena, renderer, TEST_MISSING_PACK);
            test_write_file(TEST_PPM_PATH, damaged, size);
            RendererTextureHandle texture = resource_manager_load_texture(&manager,
                                                                          TEST_PPM_PATH);
            renderer_destroy_texture(renderer, texture);
            memory_kept_tidy = memory_kept_tidy && arena.used == 0;
        }
    }
    log_set_quiet(false);

    log_info("Fuzzed %u files: %u damaged packs and %u damaged sounds still read", rounds,
             packs_loaded, sounds_read);
    test_check(run, memory_kept_tidy,
               "damaged files never crash, refused packs keep no memory, sounds stay inside");
    arena_shutdown(&arena);
}

static bool test_write_file(const char* path, const void* data, uint64_t size)
{
    FILE* file = file_open(path, "wb");
    if (!file)
    {
        return false;
    }

    bool written = size == 0 || fwrite(data, 1, (size_t)size, file) == size;
    return fclose(file) == 0 && written;
}

// Writes a pack header for entry_count entries; returns its size.
static uint32_t test_pack_begin(uint8_t* pack, uint32_t entry_count)
{
    memcpy(pack, &PAK_MAGIC, 4);
    memcpy(pack + 4, &PAK_VERSION, 4);
    memcpy(pack + 8, &entry_count, 4);
    return TEST_PACK_HEADER_SIZE;
}

// Appends an entry the way pack_resources writes it; returns the new size.
static uint32_t test_pack_add(uint8_t* pack, uint32_t size, ResourceType type, const char* path,
                              const void* data, uint64_t data_size)
{
    uint32_t type_value = (uint32_t)type;
    uint32_t path_length = (uint32_t)strlen(path);
    memcpy(pack + size, &type_value, 4);
    memcpy(pack + size + 4, &path_length, 4);
    memcpy(pack + size + 8, &data_size, 8);
    memcpy(pack + size + 16, path, path_length);
    memcpy(pack + size + 16 + path_length, data, (size_t)data_size);
    return size + 16 + path_length + (uint32_t)data_size;
}

// Writes a PCM WAV with the given format and data_bytes of silence; returns its size.
static uint32_t test_make_wav(uint8_t* wav, uint16_t channels, uint16_t bits, uint32_t data_bytes)
{
    uint32_t riff_size = TEST_WAV_HEADER_SIZE - 8 + data_bytes;
    uint32_t fmt_size = 16;
    uint16_t pcm = 1;
    uint16_t block_align = (uint16_t)(channels * bits / 8);
    uint32_t byte_rate = TEST_WAV_RATE * block_align;
    memcpy(wav, "RIFF", 4);
    memcpy(wav + 4, &riff_size, 4);
    memcpy(wav + 8, "WAVEfmt ", 8);
    memcpy(wav + 16, &fmt_size, 4);
    memcpy(wav + TEST_WAV_FORMAT_OFFSET, &pcm, 2);
    memcpy(wav + TEST_WAV_CHANNELS_OFFSET, &channels, 2);
    memcpy(wav + TEST_WAV_RATE_OFFSET, &TEST_WAV_RATE, 4);
    memcpy(wav + 28, &byte_rate, 4);
    memcpy(wav + 32, &block_align, 2);
    memcpy(wav + TEST_WAV_BITS_OFFSET, &bits, 2);
    memcpy(wav + 36, "data", 4);
    memcpy(wav + TEST_WAV_DATA_SIZE_OFFSET, &data_bytes, 4);
    memset(wav + TEST_WAV_HEADER_SIZE, 0, data_bytes);
    return TEST_WAV_HEADER_SIZE + data_bytes;
}

// Writes the pack bytes to a file and starts a resource manager on it, with the arena emptied
// first; returns whether it loaded.
static bool test_load_pack(ResourceManager* manager, Arena* arena, RendererState* renderer,
                           const uint8_t* pack, uint32_t size)
{
    arena_reset(arena);
    test_write_file(TEST_PACK_PATH, pack, size);
    resource_manager_init(manager, arena, renderer, TEST_PACK_PATH);
    return manager->packed_mode;
}

// Writes text as the test PPM and loads it; returns whether it failed and left the arena alone.
static bool test_ppm_fails_cleanly(ResourceManager* manager, const char* text)
{
    uint64_t used = manager->arena->used;
    test_write_file(TEST_BAD_PPM_PATH, text, strlen(text));
    RendererTextureHandle texture = resource_manager_load_texture(manager, TEST_BAD_PPM_PATH);
    return texture.value == 0 && manager->arena->used == used;
}

// Misuse a game could make by mistake or with bad data: nothing may crash, hang or corrupt
// another texture. Leaves a plain renderer running.
static void test_renderer_misuse(TestRun* run, RendererState* renderer,
                                 const PlatformState& platform)
{
    if (!test_restart_renderer(renderer, platform, 1))
    {
        test_check(run, false, "the renderer restarts for the misuse tests");
        return;
    }

    // A slot reused as often as 16 bits count: the very first handle must stay dead.
    RendererTextureHandle first = test_create_texture(renderer);
    renderer_destroy_texture(renderer, first);
    RendererTextureHandle latest = {};
    for (uint32_t round = 0; round < TEST_STALE_ROUNDS; ++round)
    {
        latest = test_create_texture(renderer);
        renderer_destroy_texture(renderer, latest);
    }
    latest = test_create_texture(renderer);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, first, RendererRect{ 0, 0, 1, 1 });
    renderer_end_frame(renderer);
    test_check(run, latest.value != 0 && renderer_get_frame_stats(*renderer).quads == 0,
               "a handle stays dead after 65536 reuses of its slot (where 16 bits wrapped)");
    renderer_destroy_texture(renderer, latest);

    log_info("The next errors are expected: the tests misuse the renderer on purpose");
    for (uint32_t slot = 1; slot <= TEST_GUESSED_HANDLES; ++slot)
    {
        renderer_destroy_texture(renderer, RendererTextureHandle{ slot });
    }
    test_check(run, test_red_rect_shows(renderer),
               "guessing the white texture's handle can't destroy it");

    RendererTextureDescription description = { 2, 2, nullptr };
    uint32_t four_pixels[4] = { RED_PIXEL, RED_PIXEL, RED_PIXEL, RED_PIXEL };
    description.pixels = four_pixels;
    description.updatable = true;
    RendererTextureHandle plain = renderer_create_texture(renderer, description);
    description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle smooth = renderer_create_texture(renderer, description);
    test_check(run, !renderer_update_texture(renderer, plain, 1, 0, INT32_MAX, 1, four_pixels) &&
                    !renderer_update_texture(renderer, smooth, 1, 0, INT32_MAX, 1, four_pixels) &&
                    !renderer_update_texture(renderer, smooth, 0, 1, 1, INT32_MAX, four_pixels),
               "an update region that overflows is refused (it used to hang)");
    test_check(run, renderer_update_texture(renderer, smooth, 1, 1, 1, 1, four_pixels),
               "the last pixel can still be updated");
    renderer_destroy_texture(renderer, smooth);
    renderer_destroy_texture(renderer, plain);

    // Half-transparent red over grey: ALPHA gives 0.75, 0.25, 0.25; any other mode differs.
    renderer_begin_frame(renderer, RendererColor{ 0.5f, 0.5f, 0.5f });
    renderer_set_blend_mode(renderer, RendererBlendMode::ALPHA);
    renderer_set_blend_mode(renderer, (RendererBlendMode)TEST_NOT_A_BLEND_MODE);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0, 0.5f });
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor black = { 0, 0, 0 };
    test_check(run, captured && test_pixel_near(pixels.data(), SQUARE_CENTER, SQUARE_CENTER,
                                                0.75f, 0.25f, 0.25f),
               "a blend mode that isn't one is refused and the last one stays");

    // A NaN scissor is an empty one (its edges become 0): nothing draws through it.
    float nan = NAN;
    RendererRect everything = { 0, 0, (float)WINDOW_SIZE, (float)WINDOW_SIZE };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_scissor(renderer, RendererRect{ nan, nan, nan, nan });
    renderer_draw_rect(renderer, everything, RendererColor{ 1, 1, 1 });
    renderer_clear_scissor(renderer);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, nan, 0 });
    renderer_draw_rect(renderer, RendererRect{ nan, 0, nan, 1 }, RendererColor{ 1, 1, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, black),
               "a NaN scissor lets nothing through");
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red),
               "a NaN color channel is 0 and a NaN rect draws nothing");

    // With a fixed game size, the game image is one of the renderer's own textures too.
    renderer_shutdown(renderer);
    RendererDescription fixed = {};
    fixed.native_window = platform.window_handle;
    fixed.width = WINDOW_SIZE;
    fixed.height = WINDOW_SIZE;
    fixed.game_width = TEST_FIXED_GAME_WIDTH;
    fixed.game_height = TEST_FIXED_GAME_HEIGHT;
    bool started = renderer_init(renderer, fixed);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    // Handle 1 is the white texture: drawing it is harmless and allowed, so it isn't drawn here.
    for (uint32_t slot = 1; slot <= TEST_GUESSED_HANDLES; ++slot)
    {
        renderer_set_render_target(renderer, RendererTextureHandle{ slot });
        if (slot > 1)
        {
            renderer_draw_texture(renderer, RendererTextureHandle{ slot }, test_square(1, 1));
        }
        renderer_destroy_texture(renderer, RendererTextureHandle{ slot });
    }
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_rect(renderer, RendererRect{ 0, 0, 4, 4 }, RendererColor{ 1, 0, 0 });
    std::array<uint8_t, TEST_FIXED_GAME_WIDTH * TEST_FIXED_GAME_HEIGHT * 4> tiny = {};
    int32_t width = 0;
    int32_t height = 0;
    captured = renderer_capture_frame(renderer, tiny.data(), tiny.size(), &width, &height);
    renderer_end_frame(renderer);
    // The guessed handles were drawn at square (1, 1): it must still be the clear color.
    const uint8_t* guessed = tiny.data() + (SQUARE_CENTER * 2 * TEST_FIXED_GAME_WIDTH +
                                            (int32_t)SQUARE_SIZE + 2) * RGBA_BYTES_PER_PIXEL;
    test_check(run, started && captured && tiny[0] == CHANNEL_MAX && tiny[1] == 0 &&
                    guessed[0] == 0 && guessed[1] == 0 && guessed[2] == 0,
               "guessed handles can't draw into, draw from or destroy the game image");

    // A size the GPU refuses: the renderer stops cleanly, and every call is safe afterwards.
    bool resized = renderer_resize(renderer, TEST_REFUSED_WINDOW, TEST_REFUSED_WINDOW);
    test_check(run, !resized && renderer_is_device_lost(*renderer),
               "a window size the GPU refuses stops the renderer");
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_clear(renderer, RendererColor{ 1, 0, 0 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    captured = renderer_capture_frame(renderer, tiny.data(), tiny.size(), &width, &height);
    renderer_end_frame(renderer);
    renderer_wait_for_frame(renderer);
    test_check(run, !captured && !renderer_resize(renderer, WINDOW_SIZE, WINDOW_SIZE),
               "a stopped renderer draws nothing, captures nothing and can't resize");

    test_check(run, test_restart_renderer(renderer, platform, 1),
               "a stopped renderer can be started again");
}

// The chaos run on the plain renderer, then on one with every opt-in feature: a fixed game size
// scaled with FIT, 4x anti-aliasing and gamma correction. Leaves a plain renderer running.
static void test_renderer_chaos(TestRun* run, RendererState* renderer,
                                const PlatformState& platform, uint64_t seed)
{
    test_chaos_run(run, renderer, "plain", seed);

    renderer_shutdown(renderer);
    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.game_width = TEST_FIXED_GAME_WIDTH;
    description.game_height = TEST_FIXED_GAME_HEIGHT;
    description.scale_mode = RendererScaleMode::FIT;
    description.multisample_count = ANTI_ALIASING_SAMPLES;
    description.gamma_correct = true;
    bool started = renderer_init(renderer, description);
    test_check(run, started, "a renderer with every opt-in feature starts");
    if (started)
    {
        test_chaos_run(run, renderer, "every opt-in feature", seed);
    }

    test_check(run, test_restart_renderer(renderer, platform, 1),
               "the plain renderer starts again after the chaos");
}

// Random valid calls for many frames. Nothing may log a problem, crash or lose the device.
// Render targets are never drawn into themselves and shader textures are never the current
// target: those are refused with a warning on purpose.
static void test_chaos_run(TestRun* run, RendererState* renderer, const char* setup,
                           uint64_t seed)
{
    uint64_t state = seed;
    Font font = {};
    bool font_ready = font_init(&font, renderer);
    RendererTextureHandle textures[TEST_CHAOS_TEXTURES] = {};
    RendererTextureHandle targets[TEST_CHAOS_TARGETS] = {};
    for (RendererTextureHandle& texture : textures)
    {
        texture = test_chaos_texture(renderer, &state);
    }
    for (RendererTextureHandle& target : targets)
    {
        target = renderer_create_render_target(renderer, (int32_t)TEST_CHAOS_TEXTURE_SIZE * 4,
                                               (int32_t)TEST_CHAOS_TEXTURE_SIZE * 4);
    }
    const char* shader_paths[] = { RED_SHADER, PARAMETER_SHADER, SWIZZLE_SHADER, MASK_SHADER,
                                   SHADER_TEXTURE_SHADER };
    RendererShaderHandle shaders[sizeof(shader_paths) / sizeof(shader_paths[0])] = {};
    for (uint32_t index = 0; index < sizeof(shader_paths) / sizeof(shader_paths[0]); ++index)
    {
        shaders[index] = test_create_shader(renderer, shader_paths[index]);
    }
    uint32_t shader_count = sizeof(shaders) / sizeof(shaders[0]);

    uint32_t pixels[TEST_CHAOS_TEXTURE_SIZE * TEST_CHAOS_TEXTURE_SIZE];
    RendererVertex vertices[TEST_CHAOS_MESH_VERTICES];
    uint16_t indices[TEST_CHAOS_MESH_INDICES];
    char text[TEST_CHAOS_TEXT_LENGTH + 1];
    uint32_t problems_before = log_get_problem_count();
    uint64_t quads = 0;
    bool all_ready = font_ready;
    for (RendererTextureHandle texture : textures)
    {
        all_ready = all_ready && texture.value != 0;
    }

    for (uint32_t frame = 0; frame < TEST_CHAOS_FRAMES; ++frame)
    {
        if (frame % 37 == 36)
        {
            int32_t size = TEST_CHAOS_MIN_WINDOW +
                           (int32_t)(test_random(&state) %
                                     (TEST_CHAOS_MAX_WINDOW - TEST_CHAOS_MIN_WINDOW));
            renderer_resize(renderer, size, size + (int32_t)(test_random(&state) % 7));
        }

        renderer_begin_frame(renderer, test_random_color(&state));
        RendererTextureHandle current_target = {};
        uint32_t calls = (uint32_t)(test_random(&state) % TEST_CHAOS_MAX_CALLS);
        for (uint32_t call = 0; call < calls; ++call)
        {
            RendererTextureHandle texture = textures[test_random(&state) % TEST_CHAOS_TEXTURES];
            RendererTextureHandle target = targets[test_random(&state) % TEST_CHAOS_TARGETS];
            // A target can be drawn from unless it is the one being drawn into.
            RendererTextureHandle source = (test_random(&state) % 4 == 0 &&
                                            target.value != current_target.value)
                                               ? target
                                               : texture;
            switch (test_random(&state) % TEST_CHAOS_CALL_KINDS)
            {
                case 0:
                case 1:
                    renderer_draw_rect(renderer, test_random_rect(&state),
                                       test_random_color(&state));
                    break;

                case 2:
                case 3:
                    renderer_draw_texture(renderer, source, test_random_rect(&state));
                    break;

                case 4:
                    renderer_draw_texture_region(renderer, source, test_random_rect(&state),
                                                 test_random_rect(&state),
                                                 test_random_color(&state));
                    break;

                case 5:
                case 6:
                {
                    RendererSprite sprite = {};
                    sprite.texture = source;
                    sprite.rect = test_random_rect(&state);
                    sprite.source = (test_random(&state) % 2 == 0) ? test_random_rect(&state)
                                                            : RendererRect{};
                    sprite.color = test_random_color(&state);
                    sprite.flip_x = test_random(&state) % 2 == 0;
                    sprite.flip_y = test_random(&state) % 2 == 0;
                    sprite.rotation = test_random_float(&state, -10.0f, 10.0f);
                    sprite.pivot = { test_random_float(&state, -1.0f, 2.0f),
                                     test_random_float(&state, -1.0f, 2.0f) };
                    renderer_draw_sprite(renderer, sprite);
                    break;
                }

                case 7:
                {
                    RendererPoint points[3];
                    RendererColor colors[3];
                    for (uint32_t corner = 0; corner < 3; ++corner)
                    {
                        points[corner] = { test_random_float(&state, -8.0f, TEST_CHAOS_SPAN),
                                           test_random_float(&state, -8.0f, TEST_CHAOS_SPAN) };
                        colors[corner] = test_random_color(&state);
                    }
                    renderer_draw_triangle(renderer, points, colors);
                    break;
                }

                case 8:
                {
                    for (RendererVertex& vertex : vertices)
                    {
                        vertex = { test_random_float(&state, 0.0f, TEST_CHAOS_SPAN),
                                   test_random_float(&state, 0.0f, TEST_CHAOS_SPAN),
                                   test_random_float(&state, 0.0f, 1.0f),
                                   test_random_float(&state, 0.0f, 1.0f),
                                   test_random_color(&state) };
                    }
                    for (uint16_t& index : indices)
                    {
                        index = (uint16_t)(test_random(&state) % TEST_CHAOS_MESH_VERTICES);
                    }
                    RendererTextureHandle mesh_texture = test_random(&state) % 3 == 0
                                                             ? RendererTextureHandle{}
                                                             : source;
                    renderer_draw_mesh(renderer, mesh_texture, vertices,
                                       TEST_CHAOS_MESH_VERTICES, indices,
                                       (uint32_t)(test_random(&state) % 9) * 3);
                    break;
                }

                case 9:
                {
                    RendererPoint from = { test_random_float(&state, 0.0f, TEST_CHAOS_SPAN),
                                           test_random_float(&state, 0.0f, TEST_CHAOS_SPAN) };
                    RendererPoint to = { test_random_float(&state, 0.0f, TEST_CHAOS_SPAN),
                                         test_random_float(&state, 0.0f, TEST_CHAOS_SPAN) };
                    shapes_draw_line(renderer, from, to, test_random_float(&state, 0.0f, 6.0f),
                                     test_random_color(&state));
                    shapes_draw_rect_outline(renderer, test_random_rect(&state),
                                             test_random_float(&state, 0.0f, 4.0f),
                                             test_random_color(&state));
                    break;
                }

                case 10:
                {
                    RendererPoint center = { test_random_float(&state, 0.0f, TEST_CHAOS_SPAN),
                                             test_random_float(&state, 0.0f, TEST_CHAOS_SPAN) };
                    float radius = test_random_float(&state, 0.0f, TEST_CHAOS_SPAN);
                    shapes_draw_circle(renderer, center, radius, test_random_color(&state));
                    shapes_draw_circle_outline(renderer, center, radius,
                                               test_random_float(&state, 0.0f, 8.0f),
                                               test_random_color(&state));
                    break;
                }

                case 11:
                    for (uint32_t index = 0; index < TEST_CHAOS_TEXT_LENGTH; ++index)
                    {
                        text[index] = (char)(1 + test_random(&state) % 255);
                    }
                    text[TEST_CHAOS_TEXT_LENGTH] = 0;
                    font_draw_text(renderer, font, text, test_random_float(&state, -8.0f, 64.0f),
                                   test_random_float(&state, -8.0f, 64.0f),
                                   test_random_float(&state, 0.5f, 3.0f),
                                   test_random_color(&state));
                    break;

                case 12:
                    renderer_set_blend_mode(renderer,
                                            (RendererBlendMode)(test_random(&state) % 4));
                    break;

                case 13:
                    renderer_set_scissor(renderer, test_random_rect(&state));
                    break;

                case 14:
                    renderer_clear_scissor(renderer);
                    break;

                case 15:
                {
                    RendererCamera camera = { test_random_float(&state, -TEST_CHAOS_FAR,
                                                                TEST_CHAOS_FAR),
                                              test_random_float(&state, -64.0f, 64.0f),
                                              test_random_float(&state, 0.25f, 4.0f) };
                    if (test_random(&state) % 2)
                    {
                        camera.x = test_random_float(&state, -64.0f, 64.0f);
                    }
                    renderer_set_camera(renderer, camera);
                    break;
                }

                case 16:
                    renderer_set_screen_space(renderer);
                    break;

                case 17:
                    current_target = test_random(&state) % 3 == 0 ? RendererTextureHandle{}
                                                                  : target;
                    renderer_set_render_target(renderer, current_target);
                    break;

                case 18:
                    renderer_clear(renderer, test_random_color(&state));
                    break;

                case 19:
                {
                    uint32_t pick = (uint32_t)(test_random(&state) % (shader_count + 1));
                    renderer_set_shader(renderer, pick == shader_count ? RendererShaderHandle{}
                                                                       : shaders[pick]);
                    RendererShaderParameters parameters = {};
                    for (float& value : parameters.values)
                    {
                        value = test_random_float(&state, -2.0f, 2.0f);
                    }
                    renderer_set_shader_parameters(renderer, parameters);
                    break;
                }

                case 20:
                {
                    RendererTextureHandle extra[4];
                    uint32_t count = (uint32_t)(test_random(&state) % 5);
                    for (uint32_t index = 0; index < count; ++index)
                    {
                        extra[index] = textures[test_random(&state) % TEST_CHAOS_TEXTURES];
                    }
                    renderer_set_shader_textures(renderer, count ? extra : nullptr, count);
                    break;
                }

                case 21:
                {
                    uint32_t index = (uint32_t)(test_random(&state) % TEST_CHAOS_TEXTURES);
                    int32_t x = (int32_t)(test_random(&state) % TEST_CHAOS_TEXTURE_SIZE);
                    int32_t y = (int32_t)(test_random(&state) % TEST_CHAOS_TEXTURE_SIZE);
                    int32_t width = 1 + (int32_t)(test_random(&state) %
                                                  (TEST_CHAOS_TEXTURE_SIZE - x));
                    int32_t height = 1 + (int32_t)(test_random(&state) %
                                                   (TEST_CHAOS_TEXTURE_SIZE - y));
                    for (uint32_t& pixel : pixels)
                    {
                        pixel = (uint32_t)test_random(&state);
                    }
                    renderer_update_texture(renderer, textures[index], x, y, width, height,
                                            pixels);
                    break;
                }

                case 22:
                {
                    // Destroyed while possibly in the batch, set as a shader texture or drawn
                    // earlier this frame; made again at once so the pool stays live.
                    uint32_t index = (uint32_t)(test_random(&state) % TEST_CHAOS_TEXTURES);
                    renderer_destroy_texture(renderer, textures[index]);
                    textures[index] = test_chaos_texture(renderer, &state);
                    all_ready = all_ready && textures[index].value != 0;
                    break;
                }

                default:
                {
                    // A render target destroyed mid-frame, maybe while drawn into, then remade.
                    uint32_t index = (uint32_t)(test_random(&state) % TEST_CHAOS_TARGETS);
                    if (targets[index].value == current_target.value)
                    {
                        current_target = {};
                    }
                    renderer_destroy_texture(renderer, targets[index]);
                    targets[index] = renderer_create_render_target(
                        renderer, (int32_t)TEST_CHAOS_TEXTURE_SIZE * 4,
                        (int32_t)TEST_CHAOS_TEXTURE_SIZE * 4);
                    all_ready = all_ready && targets[index].value != 0;
                    break;
                }
            }
        }

        renderer_end_frame(renderer);
        quads += renderer_get_frame_stats(*renderer).quads;
    }

    uint32_t problems = log_get_problem_count() - problems_before;
    log_info("Chaos (%s): %u frames, %llu quads, %u problems logged", setup, TEST_CHAOS_FRAMES,
             quads, problems);
    test_check(run, all_ready, "the chaos test's textures, targets and font were all created");
    test_check(run, problems == 0 && !renderer_is_device_lost(*renderer),
               "frames of random valid calls log no problem (and no Direct3D debug message)");
    renderer_resize(renderer, WINDOW_SIZE, WINDOW_SIZE);
    for (RendererTextureHandle texture : textures)
    {
        renderer_destroy_texture(renderer, texture);
    }
    for (RendererTextureHandle target : targets)
    {
        renderer_destroy_texture(renderer, target);
    }
    for (RendererShaderHandle shader : shaders)
    {
        renderer_destroy_shader(renderer, shader);
    }
    font_shutdown(&font, renderer);

    // Read back at the game size, which with a fixed game size isn't the window's.
    int32_t game_width = 0;
    int32_t game_height = 0;
    renderer_get_game_size(*renderer, &game_width, &game_height);
    static uint8_t after[FRAME_BYTES];
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, RendererRect{ 0, 0, 4, 4 }, RendererColor{ 1, 0, 0 });
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, after, sizeof(after), &width, &height);
    renderer_end_frame(renderer);
    const uint8_t* corner = after + (game_width + 1) * RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && width == game_width && corner[0] == CHANNEL_MAX &&
                    corner[1] == 0,
               "the renderer draws normally after the chaos");
}

static float test_random_float(uint64_t* state, float low, float high)
{
    float unit = (float)(test_random(state) >> 40) / (float)(1ull << 24);
    return low + (high - low) * unit;
}

static RendererColor test_random_color(uint64_t* state)
{
    return RendererColor{ test_random_float(state, 0.0f, 1.0f),
                          test_random_float(state, 0.0f, 1.0f),
                          test_random_float(state, 0.0f, 1.0f),
                          test_random_float(state, 0.0f, 1.0f) };
}

// A rect mostly on screen, sometimes partly or far off it, sometimes empty.
static RendererRect test_random_rect(uint64_t* state)
{
    float reach = test_random(state) % 16 == 0 ? TEST_CHAOS_FAR : TEST_CHAOS_SPAN;
    return RendererRect{ test_random_float(state, -16.0f, reach),
                         test_random_float(state, -16.0f, TEST_CHAOS_SPAN),
                         test_random_float(state, 0.0f, TEST_CHAOS_SPAN / 2.0f),
                         test_random_float(state, 0.0f, TEST_CHAOS_SPAN / 2.0f) };
}

// An updatable texture of random pixels, PIXEL or SMOOTH.
static RendererTextureHandle test_chaos_texture(RendererState* renderer, uint64_t* state)
{
    uint32_t pixels[TEST_CHAOS_TEXTURE_SIZE * TEST_CHAOS_TEXTURE_SIZE];
    for (uint32_t& pixel : pixels)
    {
        pixel = (uint32_t)test_random(state);
    }

    RendererTextureDescription description = {};
    description.width = (int32_t)TEST_CHAOS_TEXTURE_SIZE;
    description.height = (int32_t)TEST_CHAOS_TEXTURE_SIZE;
    description.pixels = pixels;
    description.updatable = true;
    description.filter = (test_random(state) % 2 == 0) ? RendererTextureFilter::SMOOTH
                                                : RendererTextureFilter::PIXEL;
    return renderer_create_texture(renderer, description);
}

// Shows the test window, fills the game image with red for a few frames and reads the window's
// pixels back: at least a quarter of them must be red (the rest are the black bars). Hides the
// window again.
static bool test_window_shows_red(const PlatformState& platform, RendererState* renderer)
{
    HWND window = (HWND)platform.window_handle;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    for (uint32_t frame = 0; frame < TEST_WINDOW_FRAMES; ++frame)
    {
        renderer_wait_for_frame(renderer);
        renderer_begin_frame(renderer, RendererColor{ 1, 0, 0 });
        renderer_end_frame(renderer);
    }

    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = WINDOW_SIZE;
    info.bmiHeader.biHeight = -WINDOW_SIZE;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap)
    {
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        ShowWindow(window, SW_HIDE);
        return false;
    }

    HGDIOBJ previous = SelectObject(memory, bitmap);
    bool printed = PrintWindow(window, memory, PW_CLIENTONLY | TEST_PRINT_FULL_CONTENT) != FALSE;

    uint32_t red = 0;
    const uint8_t* pixels = (const uint8_t*)bits;
    for (int32_t index = 0; printed && index < WINDOW_SIZE * WINDOW_SIZE; ++index)
    {
        const uint8_t* pixel = pixels + index * RGBA_BYTES_PER_PIXEL;
        red += (pixel[2] > 200 && pixel[1] < 50 && pixel[0] < 50) ? 1 : 0;
    }

    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    ShowWindow(window, SW_HIDE);
    return printed && red * 100 >= TEST_MIN_RED_PERCENT * WINDOW_SIZE * WINDOW_SIZE;
}

// Restarts the renderer in turn plain, with a fixed game size, anti-aliased and gamma-correct,
// each time with textures, render targets, a shader and a font left alive for renderer_shutdown
// to free. Leaves a plain renderer running.
static void test_renderer_leaks(TestRun* run, RendererState* renderer,
                                const PlatformState& platform)
{
    // Measured after 30 restarts and again after 10 more: a leak is over the limit both times,
    // while a one-off spike in driver memory is gone by the second look.
    TestResources before = {};
    TestResources first_look = {};
    uint32_t total = TEST_LEAK_WARMUP + TEST_LEAK_RENDERER_ROUNDS + TEST_LEAK_CONFIRM_ROUNDS;
    for (uint32_t round = 0; round < total; ++round)
    {
        if (round == TEST_LEAK_WARMUP)
        {
            before = test_measure_resources();
        }

        if (round == TEST_LEAK_WARMUP + TEST_LEAK_RENDERER_ROUNDS)
        {
            first_look = test_measure_resources();
        }

        renderer_shutdown(renderer);
        RendererDescription description = {};
        description.native_window = platform.window_handle;
        description.width = WINDOW_SIZE;
        description.height = WINDOW_SIZE;
        description.game_width = round % 4 == 1 ? TEST_FIXED_GAME_WIDTH : 0;
        description.game_height = round % 4 == 1 ? TEST_FIXED_GAME_HEIGHT : 0;
        description.multisample_count = round % 4 == 2 ? ANTI_ALIASING_SAMPLES : 1;
        description.gamma_correct = round % 4 == 3;
        if (!renderer_init(renderer, description))
        {
            test_check(run, false, "the renderer restarts for the leak test");
            return;
        }

        static uint32_t big_pixels[TEST_LEAK_TEXTURE_SIZE * TEST_LEAK_TEXTURE_SIZE];
        RendererTextureDescription big = { TEST_LEAK_TEXTURE_SIZE, TEST_LEAK_TEXTURE_SIZE,
                                           big_pixels };
        big.filter = (round % 2 == 0) ? RendererTextureFilter::PIXEL
                                      : RendererTextureFilter::SMOOTH;
        for (uint32_t index = 0; index < TEST_LEAK_TEXTURES; ++index)
        {
            if (index % 2 == 0)
            {
                renderer_create_render_target(renderer, TEST_LEAK_TEXTURE_SIZE,
                                              TEST_LEAK_TEXTURE_SIZE);
            }
            else
            {
                renderer_create_texture(renderer, big);
            }
        }
        test_create_shader(renderer, RED_SHADER);
        Font font = {};
        font_init(&font, renderer);
        renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
        font_draw_text(renderer, font, "LEAK", 0, 0, 1, RendererColor{ 1, 1, 1 });
        renderer_end_frame(renderer);
    }

    TestResources after = test_measure_resources();
    bool first_fine = test_resources_grew_little(before, first_look, "renderer, 30 restarts", 0);
    bool second_fine = test_resources_grew_little(before, after, "renderer, 40 restarts", 0);
    test_check(run, first_fine || second_fine,
               "restarting the renderer 40 times leaks no memory, handles or GPU memory");
    test_check(run, test_restart_renderer(renderer, platform, 1),
               "the plain renderer starts again after the leak test");
}

// Starts and stops the platform (window, class, SDL) many times; after the main platform is down.
static void test_platform_leaks(TestRun* run)
{
    TestResources before = {};
    bool all_started = true;
    for (uint32_t round = 0; round < TEST_LEAK_WARMUP + TEST_LEAK_PLATFORM_ROUNDS; ++round)
    {
        if (round == TEST_LEAK_WARMUP)
        {
            before = test_measure_resources();
        }

        PlatformState platform = {};
        PlatformDescription description = { "leak test", WINDOW_SIZE, WINDOW_SIZE };
        description.window_mode = (round % 2 == 1) ? PlatformWindowMode::BORDERLESS_FULLSCREEN
                                            : PlatformWindowMode::WINDOWED;
        all_started = all_started && platform_init(&platform, description);
        platform_set_text_input(&platform, true);
        platform_set_cursor_confined(&platform, true);
        platform_set_cursor_visible(&platform, false);
        platform_poll_events(&platform);
        platform_shutdown(&platform);
    }

    TestResources after = test_measure_resources();
    test_check(run, all_started, "the platform starts every time");
    uint32_t sdl_handles = TEST_LEAK_PLATFORM_ROUNDS * TEST_SDL_HANDLES_PER_RESTART;
    test_check(run, test_resources_grew_little(before, after, "platform", sdl_handles),
               "starting and stopping the platform 20 times leaks nothing but SDL's known handle");
}

static TestResources test_measure_resources()
{
    TestResources resources = {};
    HANDLE process = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX memory = {};
    memory.cb = sizeof(memory);
    if (GetProcessMemoryInfo(process, (PROCESS_MEMORY_COUNTERS*)&memory, sizeof(memory)))
    {
        resources.private_bytes = memory.PrivateUsage;
    }

    DWORD handles = 0;
    GetProcessHandleCount(process, &handles);
    resources.handles = handles;
    resources.gdi_objects = GetGuiResources(process, GR_GDIOBJECTS);
    resources.user_objects = GetGuiResources(process, GR_USEROBJECTS);

    // GPU memory this process uses on the fast GPU (the one the renderer picks).
    IDXGIFactory6* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory6), (void**)&factory)))
    {
        IDXGIAdapter3* adapter = nullptr;
        if (SUCCEEDED(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                          __uuidof(IDXGIAdapter3),
                                                          (void**)&adapter)))
        {
            DXGI_QUERY_VIDEO_MEMORY_INFO info = {};
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL,
                                                        &info)))
            {
                resources.gpu_bytes = info.CurrentUsage;
            }
            adapter->Release();
        }
        factory->Release();
    }
    return resources;
}

// Logs the growth and returns whether every measure stayed under its limit (handles: the limit
// plus allowed_handles known to leak elsewhere).
static bool test_resources_grew_little(const TestResources& before, const TestResources& after,
                                       const char* what, uint32_t allowed_handles)
{
    int64_t private_growth = (int64_t)after.private_bytes - (int64_t)before.private_bytes;
    int64_t gpu_growth = (int64_t)after.gpu_bytes - (int64_t)before.gpu_bytes;
    int32_t handle_growth = (int32_t)after.handles - (int32_t)before.handles;
    int32_t gdi_growth = (int32_t)after.gdi_objects - (int32_t)before.gdi_objects;
    int32_t user_growth = (int32_t)after.user_objects - (int32_t)before.user_objects;
    log_info("Leak check (%s): private %+lld KB, GPU %+lld KB, handles %+d, GDI %+d, USER %+d",
             what, private_growth / 1024, gpu_growth / 1024, handle_growth, gdi_growth,
             user_growth);
    return private_growth < (int64_t)TEST_LEAK_MAX_PRIVATE_BYTES &&
           gpu_growth < (int64_t)TEST_LEAK_MAX_GPU_BYTES &&
           handle_growth < (int32_t)(TEST_LEAK_MAX_HANDLES + allowed_handles) &&
           gdi_growth < (int32_t)TEST_LEAK_MAX_GUI_OBJECTS &&
           user_growth < (int32_t)TEST_LEAK_MAX_GUI_OBJECTS;
}

// Draws a red square at the top-left and returns whether it shows.
static bool test_red_rect_shows(RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    return captured && test_square_is(pixels.data(), 0, 0, TestColor{ CHANNEL_MAX, 0, 0 });
}

// The per-frame update moves frame time only; the fixed update moves physics only, one whole
// step at a time, and keeps the previous step for blending.
static void test_game_updates(TestRun* run)
{
    GameMemorySizes sizes = {};
    sizes.permanent_arena_size = TEST_GAME_ARENA_SIZE;
    sizes.frame_arena_size = TEST_GAME_ARENA_SIZE;
    sizes.level_arena_size = TEST_GAME_ARENA_SIZE;

    GameState game = {};
    if (!game_init(&game, sizes))
    {
        test_check(run, false, "the game can be created");
        return;
    }

    game_update(&game, TEST_FRAME_SECONDS);
    test_check(run, game.elapsed_seconds == TEST_FRAME_SECONDS,
               "the per-frame update adds the frame's time");
    test_check(run, game.triangle_angle_radians == 0.0f,
               "the per-frame update leaves physics alone");

    for (uint32_t step = 0; step < TEST_FIXED_STEPS; ++step)
    {
        game_fixed_update(&game);
    }

    float expected = (float)TEST_FIXED_STEPS * GAME_FIXED_STEP_SECONDS;
    float previous = (float)(TEST_FIXED_STEPS - 1) * GAME_FIXED_STEP_SECONDS;
    test_check(run, game.elapsed_seconds == TEST_FRAME_SECONDS,
               "the fixed update leaves frame time alone");
    float angle_error = fabsf(game.triangle_angle_radians - expected);
    float previous_error = fabsf(game.previous_triangle_angle_radians - previous);
    test_check(run, angle_error < TEST_FLOAT_TOLERANCE,
               "each fixed update moves physics by one step");
    test_check(run, previous_error < TEST_FLOAT_TOLERANCE,
               "the fixed update keeps the previous step for blending");

    game_shutdown(&game);

    // An arena that can't be had fails game_init, which frees the ones it already made.
    log_info("The next error is expected: the test asks the game for an impossible arena");
    TestResources before = test_measure_resources();
    sizes.level_arena_size = TEST_ARENA_IMPOSSIBLE_SIZE;
    sizes.permanent_arena_size = TEST_LEAK_MAX_PRIVATE_BYTES;
    GameState failed = {};
    bool started = game_init(&failed, sizes);
    TestResources after = test_measure_resources();
    test_check(run, !started && failed.permanent_arena.base == nullptr &&
                    failed.frame_arena.base == nullptr &&
                    after.private_bytes < before.private_bytes + TEST_LEAK_MAX_PRIVATE_BYTES / 2,
               "a game that can't get its arenas fails and frees the ones it made");
}

// The client area is the size asked for, and stays that size in pixels when the window moves to
// a monitor with another DPI (only the borders change).
static void test_window_dpi(TestRun* run, const PlatformState& platform)
{
    HWND window = (HWND)platform.window_handle;
    RECT client = {};
    GetClientRect(window, &client);
    test_check(run, client.right == platform.width && client.bottom == platform.height,
               "the platform's window size matches the client area");
    // Only the height: Windows won't make a window this narrow (64 wide comes out 120).
    test_check(run, client.bottom == WINDOW_SIZE, "the client area is the height asked for");

    RECT window_rect = {};
    GetWindowRect(window, &window_rect);
    SIZE original = { window_rect.right - window_rect.left, window_rect.bottom - window_rect.top };

    RECT expected = { 0, 0, client.right, client.bottom };
    AdjustWindowRectExForDpi(&expected, WS_OVERLAPPEDWINDOW, FALSE, 0, TEST_DPI_HIGH);
    SIZE high = {};
    BOOL answered = (BOOL)SendMessageW(window, WM_GETDPISCALEDSIZE, TEST_DPI_HIGH, (LPARAM)&high);
    test_check(run, answered && high.cx == expected.right - expected.left &&
                    high.cy == expected.bottom - expected.top,
               "at a new DPI the window asks for the size that keeps its client area");
    test_check(run, high.cx > original.cx && high.cy > original.cy,
               "at 150% the borders get thicker");

    int32_t x = window_rect.left + TEST_DPI_MOVE;
    int32_t y = window_rect.top + TEST_DPI_MOVE;
    test_check(run, test_dpi_changed(window, TEST_DPI_HIGH, x, y, high),
               "a DPI change moves and sizes the window to the suggested rect");

    test_check(run, test_dpi_changed(window, TEST_DPI_DEFAULT, window_rect.left, window_rect.top,
                                     original),
               "a DPI change back restores the window");
    GetClientRect(window, &client);
    test_check(run, client.right == platform.width && client.bottom == platform.height,
               "after the DPI changes the client area is its old size");
}

// Losing focus lets go of every key and button but keeps the mouse where it was.
static void test_window_focus(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    SendMessageW(window, WM_SETFOCUS, 0, 0);
    test_check(run, platform_is_focused(*platform), "the window reports gaining focus");

    PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(TEST_MOUSE_X, TEST_MOUSE_Y));
    PostMessageW(window, WM_KEYDOWN, 'A', 0);
    PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(TEST_MOUSE_X, TEST_MOUSE_Y));
    platform_poll_events(platform);
    test_check(run, platform_is_key_down(*platform, PlatformKey::A) &&
                    platform_is_mouse_button_down(*platform, PlatformMouseButton::LEFT),
               "a key and a mouse button are down before focus is lost");

    // Compared with where the mouse was just before, not with the posted move: someone using
    // the mouse can add a real move after it.
    int32_t mouse_x = platform->input.mouse_x;
    int32_t mouse_y = platform->input.mouse_y;
    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    test_check(run, !platform_is_focused(*platform), "the window reports losing focus");
    test_check(run, !platform_is_key_down(*platform, PlatformKey::A) &&
                    !platform_is_mouse_button_down(*platform, PlatformMouseButton::LEFT),
               "losing focus lets go of keys and mouse buttons");
    test_check(run, platform->input.mouse_x == mouse_x && platform->input.mouse_y == mouse_y,
               "losing focus keeps the mouse position");
    ReleaseCapture();
}

// Keys go by physical position, apart from the keys that share a scan code; Windows' fake
// Shift presses are ignored; the side mouse buttons are reported; every key has a name.
static void test_keys(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;

    // On a French keyboard the key where US keyboards have Q types A.
    test_send_key(window, 'A', TEST_SCAN_Q, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::Q),
               "a key reads by position: French A is the Q key");
    test_send_key(window, 'A', TEST_SCAN_Q, false, false);
    test_check(run, !platform_is_key_down(*platform, PlatformKey::Q), "letting go reads as up");

    test_send_key(window, VK_UP, TEST_SCAN_NUMPAD_8, true, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::UP),
               "the up arrow is not numpad 8");
    test_send_key(window, VK_UP, TEST_SCAN_NUMPAD_8, true, false);
    test_send_key(window, VK_NUMPAD8, TEST_SCAN_NUMPAD_8, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::NUMPAD_8),
               "numpad 8 is not the up arrow");
    test_send_key(window, VK_NUMPAD8, TEST_SCAN_NUMPAD_8, false, false);

    test_send_key(window, VK_CONTROL, TEST_SCAN_CONTROL, true, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::RIGHT_CONTROL),
               "right Ctrl is apart from left Ctrl");
    test_send_key(window, VK_CONTROL, TEST_SCAN_CONTROL, true, false);

    // With Num Lock on, Windows wraps numpad keys in fake Shift presses with the extended bit.
    test_send_key(window, VK_SHIFT, TEST_SCAN_LEFT_SHIFT, true, true);
    PlatformKey no_key = (PlatformKey)PLATFORM_KEY_COUNT;
    test_check(run, test_only_key_down(*platform, no_key), "fake Shift presses are ignored");

    test_send_key(window, VK_PAUSE, TEST_SCAN_PAUSE, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::PAUSE), "Pause is Pause");
    test_send_key(window, VK_PAUSE, TEST_SCAN_PAUSE, false, false);
    test_send_key(window, VK_NUMLOCK, TEST_SCAN_PAUSE, true, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::NUM_LOCK),
               "Num Lock is Num Lock, though it shares Pause's scan code");
    test_send_key(window, VK_NUMLOCK, TEST_SCAN_PAUSE, true, false);

    // Input made up by programs can lack a scan code; the virtual key is used then.
    test_send_key(window, VK_DELETE, 0, false, true);
    test_check(run, test_only_key_down(*platform, PlatformKey::DELETE_KEY),
               "a key without a scan code is found by its virtual key");
    test_send_key(window, VK_DELETE, 0, false, false);

    LRESULT result = SendMessageW(window, WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON1), 0);
    test_check(run, result == TRUE &&
                    platform_is_mouse_button_down(*platform, PlatformMouseButton::BACK),
               "the back side button is reported");
    SendMessageW(window, WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON1), 0);
    SendMessageW(window, WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON2), 0);
    test_check(run, platform_is_mouse_button_down(*platform, PlatformMouseButton::FORWARD) &&
                    !platform_is_mouse_button_down(*platform, PlatformMouseButton::BACK),
               "the forward side button is reported");
    SendMessageW(window, WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON2), 0);

    uint32_t unnamed = 0;
    for (uint32_t index = 0; index < PLATFORM_KEY_COUNT; ++index)
    {
        char name[PLATFORM_KEY_NAME_CAPACITY];
        if (!platform_get_key_name((PlatformKey)index, name, sizeof(name)) || name[0] == 0)
        {
            log_info("Key %u has no name", index);
            unnamed += 1;
        }
    }
    test_check(run, unnamed == 0, "every key has a name");
}

// Typed text arrives as UTF-8 only while text input is on, lasts one poll, and the system's input
// tool is on only with it.
static void test_text_input(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    test_check(run, ImmGetContext(window) == nullptr, "the input tool is off while playing");

    PostMessageW(window, WM_CHAR, 'x', 0);
    platform_poll_events(platform);
    test_check(run, platform->input.text_length == 0, "no text is collected while playing");

    platform_set_text_input(platform, true);
    HIMC context = ImmGetContext(window);
    test_check(run, context != nullptr, "the input tool is on with text input");
    ImmReleaseContext(window, context);

    for (wchar_t unit : TEST_TYPED)
    {
        PostMessageW(window, WM_CHAR, unit, 0);
    }
    platform_poll_events(platform);
    test_check(run, strcmp(platform->input.text, TEST_TYPED_UTF8) == 0 &&
                    platform->input.text_length == strlen(TEST_TYPED_UTF8),
               "typed text arrives as UTF-8, with accents, emoji and Chinese, without the tab");

    platform_poll_events(platform);
    test_check(run, platform->input.text_length == 0 && platform->input.text[0] == 0,
               "typed text lasts one poll");

    for (uint32_t index = 0; index < TEST_TYPED_FLOOD; ++index)
    {
        PostMessageW(window, WM_CHAR, 0x00e9, 0);
    }
    platform_poll_events(platform);
    uint32_t length = platform->input.text_length;
    test_check(run, length == PLATFORM_TEXT_CAPACITY - 2 && platform->input.text[length] == 0,
               "too much text in one poll is cut at a whole character");

    platform_set_text_input(platform, false);
    test_check(run, ImmGetContext(window) == nullptr, "the input tool is off again");
}

// The cursor hides over the drawing area, stays inside it while confined and focused, and the
// platform knows when the mouse is over the window.
static void test_cursor(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    LPARAM over_drawing_area = MAKELPARAM(HTCLIENT, WM_MOUSEMOVE);

    // Checked straight after the move: the real cursor is elsewhere, so Windows soon queues a
    // WM_MOUSELEAVE, which the poll at the end takes in.
    SendMessageW(window, WM_MOUSELEAVE, 0, 0);
    SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(TEST_MOUSE_X, TEST_MOUSE_Y));
    test_check(run, platform->input.mouse_in_window, "the mouse is over the window after a move");
    SendMessageW(window, WM_MOUSELEAVE, 0, 0);
    test_check(run, !platform->input.mouse_in_window, "the mouse is outside after it leaves");
    platform_poll_events(platform);

    platform_set_cursor_visible(platform, false);
    LRESULT handled = SendMessageW(window, WM_SETCURSOR, (WPARAM)window, over_drawing_area);
    test_check(run, handled == TRUE && GetCursor() == nullptr,
               "a hidden cursor is not shown over the drawing area");

    platform_set_cursor_visible(platform, true);
    SendMessageW(window, WM_SETCURSOR, (WPARAM)window, over_drawing_area);
    test_check(run, GetCursor() == LoadCursorW(nullptr, IDC_ARROW),
               "a shown cursor is the arrow over the drawing area");

    SendMessageW(window, WM_SETFOCUS, 0, 0);
    platform_set_cursor_confined(platform, true);
    test_check(run, test_cursor_clip_is_window(window),
               "a confined cursor is kept in the drawing area");

    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    test_check(run, !test_cursor_clip_is_window(window), "losing focus lets the cursor go");
    SendMessageW(window, WM_SETFOCUS, 0, 0);
    test_check(run, test_cursor_clip_is_window(window), "regaining focus confines it again");

    platform_set_cursor_confined(platform, false);
    test_check(run, !test_cursor_clip_is_window(window), "unconfining lets the cursor go");
    SendMessageW(window, WM_KILLFOCUS, 0, 0);
}

// Returns whether the cursor is clipped to exactly the window's drawing area.
static bool test_cursor_clip_is_window(HWND window)
{
    RECT area = {};
    GetClientRect(window, &area);
    MapWindowPoints(window, nullptr, (POINT*)&area, 2);

    RECT clip = {};
    GetClipCursor(&clip);
    return clip.left == area.left && clip.top == area.top && clip.right == area.right &&
           clip.bottom == area.bottom;
}

// The window uses the icon linked into the exe (the tests link the game's), big and small.
static void test_window_icon(TestRun* run, const PlatformState& platform)
{
    HWND window = (HWND)platform.window_handle;
    HICON big_icon = (HICON)GetClassLongPtrW(window, GCLP_HICON);
    HICON small_icon = (HICON)GetClassLongPtrW(window, GCLP_HICONSM);
    HICON default_icon = LoadIconW(nullptr, IDI_APPLICATION);
    test_check(run, big_icon != nullptr && big_icon != default_icon,
               "the window has the exe's icon");
    test_check(run, small_icon != nullptr && small_icon != big_icon,
               "the window has a small icon of its own size");
}

// Borderless and exclusive fullscreen cover the monitor without borders; windowed comes back
// to its place and size; sizes asked for in fullscreen apply on return. Exclusive fullscreen is
// only taken while the window is shown and in front, so the hidden test window stays out of it.
static void test_window_modes(TestRun* run, PlatformState* platform, RendererState* renderer)
{
    HWND window = (HWND)platform->window_handle;
    RECT windowed = {};
    GetWindowRect(window, &windowed);
    RECT client = {};
    GetClientRect(window, &client);

    platform_set_window_mode(platform, PlatformWindowMode::BORDERLESS_FULLSCREEN);
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    test_check(run, (style & WS_CAPTION) == 0 && (style & WS_THICKFRAME) == 0,
               "borderless fullscreen has no borders");
    test_check(run, test_window_covers_monitor(window),
               "borderless fullscreen covers the monitor");
    test_check(run, test_client_size_is(window, platform->width, platform->height),
               "the platform's size follows fullscreen");
    test_check(run, !IsWindowVisible(window), "changing the mode doesn't show a hidden window");

    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    RECT back = {};
    GetWindowRect(window, &back);
    test_check(run, EqualRect(&back, &windowed) &&
                    test_client_size_is(window, client.right, client.bottom),
               "windowed comes back to its place and size");
    test_check(run, (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION,
               "windowed has its borders back");

    bool sized = platform_set_window_size(platform, TEST_WINDOWED_WIDTH, TEST_WINDOWED_HEIGHT);
    bool sized_right = test_client_size_is(window, TEST_WINDOWED_WIDTH, TEST_WINDOWED_HEIGHT);
    test_check(run, sized && sized_right, "the windowed size can be set");
    test_check(run, !platform_set_window_size(platform, 0, TEST_WINDOWED_HEIGHT),
               "a size of 0 is refused");

    platform_set_window_mode(platform, PlatformWindowMode::EXCLUSIVE_FULLSCREEN);
    renderer_set_exclusive_fullscreen(renderer, true);
    test_check(run, test_window_covers_monitor(window),
               "exclusive fullscreen's window covers the monitor");
    test_check(run, platform_set_window_size(platform, TEST_LATER_WIDTH, TEST_LATER_HEIGHT) &&
                    test_window_covers_monitor(window),
               "a size set in fullscreen doesn't change fullscreen");

    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f, 1.0f });
    renderer_end_frame(renderer);
    test_check(run, !renderer_is_exclusive_fullscreen(*renderer),
               "a hidden window doesn't take the display");

    renderer_set_exclusive_fullscreen(renderer, false);
    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    test_check(run, test_client_size_is(window, TEST_LATER_WIDTH, TEST_LATER_HEIGHT),
               "back in a window, the size set in fullscreen applies");

    platform_set_window_size(platform, WINDOW_SIZE, WINDOW_SIZE);
    renderer_resize(renderer, WINDOW_SIZE, WINDOW_SIZE);
}

// Exclusive fullscreen really takes the display (it once never did: the swap chain's waitable
// object, and on two-GPU laptops the fast GPU not owning the screen, made DXGI refuse), gives it
// back when the window is minimized as alt-tab does, takes it again on return, and leaves it on
// request, all without logging a problem. Needs the window in front: on a locked screen or when
// Windows won't allow it, only the GPU exports are checked.
static void test_exclusive_fullscreen(TestRun* run, PlatformState* platform,
                                      RendererState* renderer)
{
    HMODULE exe = GetModuleHandleW(nullptr);
    const DWORD* nvidia = (const DWORD*)(void*)GetProcAddress(exe, "NvOptimusEnablement");
    const int* amd =
        (const int*)(void*)GetProcAddress(exe, "AmdPowerXpressRequestHighPerformance");
    test_check(run, nvidia && *nvidia == 1 && amd && *amd == 1,
               "the exe asks two-GPU laptops for the fast GPU (NVIDIA and AMD exports)");

    HWND window = (HWND)platform->window_handle;
    uint32_t problems = log_get_problem_count();
    platform_set_window_mode(platform, PlatformWindowMode::EXCLUSIVE_FULLSCREEN);
    renderer_set_exclusive_fullscreen(renderer, true);
    platform_show_window(platform);
    if (!test_bring_to_front(window))
    {
        log_info("The test window can't come to the front; exclusive fullscreen is not checked");
    }
    else
    {
        test_fullscreen_frames(platform, renderer);
        test_check(run, renderer_is_exclusive_fullscreen(*renderer),
                   "a window in front takes exclusive fullscreen");

        ShowWindow(window, SW_MINIMIZE);
        test_fullscreen_frames(platform, renderer);
        test_check(run, !renderer_is_exclusive_fullscreen(*renderer) &&
                        !renderer_is_device_lost(*renderer),
                   "a minimized window gives exclusive fullscreen back and keeps running");

        ShowWindow(window, SW_RESTORE);
        bool in_front = test_bring_to_front(window);
        test_fullscreen_frames(platform, renderer);
        test_check(run, !in_front || renderer_is_exclusive_fullscreen(*renderer),
                   "exclusive fullscreen is taken again on return");
    }

    renderer_set_exclusive_fullscreen(renderer, false);
    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    test_fullscreen_frames(platform, renderer);
    test_check(run, !renderer_is_exclusive_fullscreen(*renderer) &&
                    !test_window_covers_monitor(window),
               "leaving exclusive fullscreen gives back a window");

    ShowWindow(window, SW_HIDE);
    platform_set_window_size(platform, WINDOW_SIZE, WINDOW_SIZE);
    platform_poll_events(platform);
    renderer_resize(renderer, WINDOW_SIZE, WINDOW_SIZE);
    test_check(run, test_red_rect_shows(renderer), "frames draw after exclusive fullscreen");
    test_check(run, log_get_problem_count() == problems,
               "exclusive fullscreen and alt-tab log no problems");
}

// Brings the window to the front. Windows only lets the program the player is using do that, so
// this one joins that program's input for the call. Returns whether the window is in front.
static bool test_bring_to_front(HWND window)
{
    HWND front = GetForegroundWindow();
    DWORD front_thread = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    DWORD own_thread = GetCurrentThreadId();
    bool joined = front_thread != 0 && front_thread != own_thread &&
                  AttachThreadInput(own_thread, front_thread, TRUE);
    SetForegroundWindow(window);
    if (joined)
    {
        AttachThreadInput(own_thread, front_thread, FALSE);
    }
    return GetForegroundWindow() == window;
}

// Runs frames the way a game does, so window and fullscreen changes settle.
static void test_fullscreen_frames(PlatformState* platform, RendererState* renderer)
{
    for (uint32_t frame = 0; frame < TEST_FULLSCREEN_FRAMES; ++frame)
    {
        renderer_wait_for_frame(renderer);
        platform_poll_events(platform);
        renderer_resize(renderer, platform->width, platform->height);
        renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f, 1.0f });
        renderer_end_frame(renderer);
    }
}

// Returns whether the window exactly covers its monitor.
static bool test_window_covers_monitor(HWND window)
{
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT area = {};
    GetWindowRect(window, &area);
    return EqualRect(&area, &monitor.rcMonitor) != FALSE;
}

// Returns whether the window's drawing area is width x height.
static bool test_client_size_is(HWND window, int32_t width, int32_t height)
{
    RECT client = {};
    GetClientRect(window, &client);
    return client.right == width && client.bottom == height;
}

// A virtual SDL gamepad, attached and removed while running: buttons, sticks with the deadzone,
// triggers, rumble, nothing read while unfocused.
static void test_gamepads(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    SendMessageW(window, WM_SETFOCUS, 0, 0);

    TestRumble rumble = {};
    SDL_VirtualJoystickDesc description = {};
    SDL_INIT_INTERFACE(&description);
    description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    description.naxes = SDL_GAMEPAD_AXIS_COUNT;
    description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    description.name = "pizzabox test gamepad";
    description.userdata = &rumble;
    description.Rumble = test_virtual_rumble;
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
    SDL_Joystick* joystick = id ? SDL_OpenJoystick(id) : nullptr;
    if (!joystick)
    {
        test_check(run, false, "a virtual gamepad can be attached");
        return;
    }

    platform_poll_events(platform);
    const PlatformGamepad& pad = platform->input.gamepads[0];
    test_check(run, pad.connected, "a gamepad connected while running takes slot 0");
    test_check(run, !platform->input.gamepads[1].connected, "the other slots stay empty");

    SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, TEST_AXIS_FULL);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, TEST_AXIS_INSIDE_DEADZONE);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, TEST_AXIS_FULL);
    platform_poll_events(platform);
    test_check(run, platform_is_gamepad_button_down(*platform, 0, PlatformGamepadButton::SOUTH) &&
                    !platform_is_gamepad_button_down(*platform, 0, PlatformGamepadButton::EAST),
               "a gamepad button reads down");
    test_check(run, platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::LEFT_X) == 1.0f,
               "a stick pushed all the way reads 1");
    test_check(run, platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::RIGHT_X) == 0.0f,
               "the other stick, a little off center, is in the deadzone");
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 0);
    SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, TEST_AXIS_HALF);
    platform_poll_events(platform);
    float half = platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::RIGHT_Y);
    test_check(run, fabsf(half - TEST_AXIS_HALF_READ) < TEST_AXIS_TOLERANCE,
               "a stick halfway reads (0.5 - 0.2) / 0.8 past the deadzone");
    float trigger = platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::RIGHT_TRIGGER);
    test_check(run, fabsf(trigger - 1.0f) < TEST_AXIS_TOLERANCE,
               "a trigger pulled all the way reads 1");

    test_check(run, platform_set_gamepad_rumble(platform, 0, TEST_RUMBLE_LOW, TEST_RUMBLE_HIGH,
                                                TEST_RUMBLE_SECONDS) &&
                    rumble.called && rumble.low == TEST_RUMBLE_LOW_RAW &&
                    rumble.high == TEST_RUMBLE_HIGH_RAW,
               "a gamepad rumbles at the strengths asked for");
    test_check(run, !platform_set_gamepad_rumble(platform, 1, TEST_RUMBLE_LOW, TEST_RUMBLE_HIGH,
                                                 TEST_RUMBLE_SECONDS),
               "an empty slot can't rumble");
    test_check(run, !platform_is_gamepad_button_down(*platform, TEST_NO_GAMEPAD_INDEX,
                                                     PlatformGamepadButton::SOUTH),
               "a slot past the last reads nothing");

    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    platform_poll_events(platform);
    test_check(run, pad.connected &&
                    !platform_is_gamepad_button_down(*platform, 0, PlatformGamepadButton::SOUTH) &&
                    platform_get_gamepad_axis(*platform, 0, PlatformGamepadAxis::LEFT_X) == 0.0f,
               "an unfocused window reads the gamepad as idle");

    float infinity = INFINITY;
    float nan = NAN;
    rumble = {};
    bool forever = platform_set_gamepad_rumble(platform, 0, nan, TEST_RUMBLE_HIGH, infinity);
    test_check(run, forever && rumble.called && rumble.low == 0 &&
                    rumble.high == TEST_RUMBLE_HIGH_RAW,
               "an endless rumble and a NaN strength are clamped, not undefined");

    SDL_CloseJoystick(joystick);
    SDL_DetachVirtualJoystick(id);
    platform_poll_events(platform);
    test_check(run, !pad.connected, "a removed gamepad leaves its slot");
}

// Actions from made-up platform input: pressed, down and released over frames; keys and gamepad
// buttons on one action; stick directions with partial values; any of several gamepads;
// rebinding; limits; the last device used.
static void test_actions(TestRun* run)
{
    PlatformState platform = {};
    InputState input = {};
    input_bind_key(&input, TEST_ACTION_JUMP, PlatformKey::SPACE);
    input_bind_gamepad_button(&input, TEST_ACTION_JUMP, PlatformGamepadButton::SOUTH);
    input_bind_key(&input, TEST_ACTION_RIGHT, PlatformKey::RIGHT);
    input_bind_gamepad_axis(&input, TEST_ACTION_RIGHT, PlatformGamepadAxis::LEFT_X, 1.0f);
    input_bind_gamepad_axis(&input, TEST_ACTION_LEFT, PlatformGamepadAxis::LEFT_X, -1.0f);

    input_update(&input, platform);
    test_check(run, !input_is_down(input, TEST_ACTION_JUMP), "an action starts up");

    bool* space = &platform.input.key_down[(uint32_t)PlatformKey::SPACE];
    *space = true;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_JUMP) &&
                    input_is_down(input, TEST_ACTION_JUMP) &&
                    input_get_value(input, TEST_ACTION_JUMP) == 1.0f,
               "a bound key presses its action");
    test_check(run, input_get_last_device(input) == InputDevice::KEYBOARD_MOUSE,
               "a key makes the keyboard the last device");

    input_update(&input, platform);
    test_check(run, input_is_down(input, TEST_ACTION_JUMP) &&
                    !input_is_pressed(input, TEST_ACTION_JUMP),
               "a held action is pressed only on its first frame");

    *space = false;
    input_update(&input, platform);
    test_check(run, input_is_released(input, TEST_ACTION_JUMP) &&
                    !input_is_down(input, TEST_ACTION_JUMP),
               "letting go releases the action");

    PlatformGamepad* first = &platform.input.gamepads[0];
    first->connected = true;
    first->button_down[(uint32_t)PlatformGamepadButton::SOUTH] = true;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_JUMP),
               "a bound gamepad button presses the same action");
    test_check(run, input_get_last_device(input) == InputDevice::GAMEPAD,
               "a gamepad button makes the gamepad the last device");
    first->button_down[(uint32_t)PlatformGamepadButton::SOUTH] = false;

    first->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = TEST_STICK_LIGHT;
    input_update(&input, platform);
    test_check(run, input_get_value(input, TEST_ACTION_RIGHT) == TEST_STICK_LIGHT &&
                    !input_is_down(input, TEST_ACTION_RIGHT) &&
                    input_get_value(input, TEST_ACTION_LEFT) == 0.0f,
               "a light push gives a partial value in its direction only");

    first->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = TEST_STICK_FAR;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_RIGHT),
               "a push past the threshold presses the action");
    first->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = 0.0f;

    PlatformGamepad* second = &platform.input.gamepads[1];
    second->connected = true;
    second->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = -TEST_STICK_FAR;
    input_update(&input, platform);
    test_check(run, input_is_down(input, TEST_ACTION_LEFT) &&
                    input_get_value(input, TEST_ACTION_LEFT) == TEST_STICK_FAR,
               "any connected gamepad drives the actions");
    second->axis[(uint32_t)PlatformGamepadAxis::LEFT_X] = 0.0f;

    platform.input.mouse_x = TEST_MOUSE_MOVED_X;
    input_update(&input, platform);
    test_check(run, input_get_last_device(input) == InputDevice::KEYBOARD_MOUSE,
               "moving the mouse makes the keyboard and mouse the last device");

    input_clear_action(&input, TEST_ACTION_JUMP);
    *space = true;
    input_update(&input, platform);
    test_check(run, !input_is_down(input, TEST_ACTION_JUMP),
               "a cleared action has no bindings left");
    test_check(run, input.binding_count == 3, "clearing removes only that action's bindings");
    input_bind_key(&input, TEST_ACTION_JUMP, PlatformKey::ENTER);
    platform.input.key_down[(uint32_t)PlatformKey::ENTER] = true;
    input_update(&input, platform);
    test_check(run, input_is_pressed(input, TEST_ACTION_JUMP), "a cleared action can be rebound");

    log_info("The next 2 warnings are expected: the tests bind past the limits on purpose");
    test_check(run, !input_bind_key(&input, INPUT_MAX_ACTIONS, PlatformKey::A),
               "an action past the last is refused");
    while (input.binding_count < INPUT_MAX_BINDINGS)
    {
        input_bind_key(&input, TEST_ACTION_LEFT, PlatformKey::A);
    }
    test_check(run, !input_bind_key(&input, TEST_ACTION_LEFT, PlatformKey::A),
               "a binding past the last is refused");
}

// The virtual gamepad's rumble: records the strengths it was given.
static bool SDLCALL test_virtual_rumble(void* userdata, Uint16 low, Uint16 high)
{
    TestRumble* rumble = (TestRumble*)userdata;
    rumble->called = true;
    rumble->low = low;
    rumble->high = high;
    return true;
}

// Values past every list are refused or read as nothing, never indexed; the frame's text buffer
// fills up and then drops the rest of the frame's text instead of keeping later pieces.
static void test_platform_misuse(TestRun* run, PlatformState* platform)
{
    log_info("The next errors and warnings are expected: the tests pass values that aren't valid");
    test_check(run, !platform_is_key_down(*platform, (PlatformKey)TEST_NOT_AN_ENUM) &&
                    !platform_is_mouse_button_down(*platform,
                                                   (PlatformMouseButton)TEST_NOT_AN_ENUM) &&
                    !platform_is_gamepad_button_down(*platform, 0,
                                                     (PlatformGamepadButton)TEST_NOT_AN_ENUM) &&
                    platform_get_gamepad_axis(*platform, 0,
                                              (PlatformGamepadAxis)TEST_NOT_AN_ENUM) == 0.0f,
               "keys, buttons and axes past their lists read as up and 0");
    char name[PLATFORM_KEY_NAME_CAPACITY] = "x";
    test_check(run, !platform_get_key_name((PlatformKey)TEST_NOT_AN_ENUM, name, sizeof(name)) &&
                    name[0] == 0,
               "a key past the list has no name");

    InputState input = {};
    test_check(run, !input_bind_key(&input, 0, (PlatformKey)TEST_NOT_AN_ENUM) &&
                    !input_bind_mouse_button(&input, 0, (PlatformMouseButton)TEST_NOT_AN_ENUM) &&
                    !input_bind_gamepad_button(&input, 0,
                                               (PlatformGamepadButton)TEST_NOT_AN_ENUM) &&
                    !input_bind_gamepad_axis(&input, 0, (PlatformGamepadAxis)TEST_NOT_AN_ENUM,
                                             1.0f) &&
                    input.binding_count == 0,
               "an action can't be bound to a key, button or axis that isn't one");

    PlatformWindowMode before = platform->window_mode;
    platform_set_window_mode(platform, (PlatformWindowMode)TEST_NOT_AN_ENUM);
    test_check(run, platform->window_mode == before, "a window mode that isn't one is refused");

    HWND window = (HWND)platform->window_handle;
    platform_set_text_input(platform, true);
    for (uint32_t index = 0; index < TEST_TEXT_FILLER_CHARACTERS; ++index)
    {
        PostMessageW(window, WM_CHAR, TEST_TWO_BYTE_CHARACTER, 0);
    }
    PostMessageW(window, WM_CHAR, 'a', 0);
    PostMessageW(window, WM_CHAR, TEST_THREE_BYTE_CHARACTER, 0);
    PostMessageW(window, WM_CHAR, 'b', 0);
    platform_poll_events(platform);
    uint32_t filled = TEST_TEXT_FILLER_CHARACTERS * 2 + 1;
    test_check(run, platform->input.text_length == filled &&
                    platform->input.text[filled - 1] == 'a' && platform->input.text[filled] == 0,
               "text that overflows the buffer is cut there, without later characters");
    PostMessageW(window, WM_CHAR, 'c', 0);
    platform_poll_events(platform);
    test_check(run, platform->input.text_length == 1 && platform->input.text[0] == 'c',
               "the next frame's text starts fresh");
    platform_set_text_input(platform, false);
}

// While minimized, a new size or mode is kept for when the window comes back, and the window
// stays minimized.
static void test_minimized_window(TestRun* run, PlatformState* platform)
{
    HWND window = (HWND)platform->window_handle;
    ShowWindow(window, SW_SHOWMINNOACTIVE);
    test_check(run, IsIconic(window) != FALSE, "the test window can be minimized");

    bool sized = platform_set_window_size(platform, TEST_WINDOWED_WIDTH, TEST_WINDOWED_HEIGHT);
    test_check(run, sized && IsIconic(window), "sizing a minimized window keeps it minimized");
    ShowWindow(window, SW_SHOWNOACTIVATE);
    test_check(run, test_client_size_is(window, TEST_WINDOWED_WIDTH, TEST_WINDOWED_HEIGHT),
               "the size set while minimized shows when it comes back");

    ShowWindow(window, SW_SHOWMINNOACTIVE);
    platform_set_window_mode(platform, PlatformWindowMode::BORDERLESS_FULLSCREEN);
    test_check(run, IsIconic(window) != FALSE, "going fullscreen while minimized stays minimized");
    ShowWindow(window, SW_SHOWNOACTIVATE);
    test_check(run, test_window_covers_monitor(window),
               "it comes back covering its monitor");

    ShowWindow(window, SW_SHOWMINNOACTIVE);
    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    test_check(run, IsIconic(window) != FALSE, "going windowed while minimized stays minimized");
    ShowWindow(window, SW_SHOWNOACTIVATE);
    test_check(run, test_client_size_is(window, TEST_WINDOWED_WIDTH, TEST_WINDOWED_HEIGHT) &&
                    (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION,
               "it comes back as the window it was");

    // Maximized, then fullscreen, minimized, and back to windowed: it comes back maximized.
    ShowWindow(window, SW_SHOWMAXIMIZED);
    platform_set_window_mode(platform, PlatformWindowMode::BORDERLESS_FULLSCREEN);
    ShowWindow(window, SW_SHOWMINNOACTIVE);
    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    ShowWindow(window, SW_RESTORE);
    test_check(run, IsZoomed(window) != FALSE,
               "a maximized window gone fullscreen and minimized comes back maximized");
    ShowWindow(window, SW_RESTORE);

    ShowWindow(window, SW_HIDE);
    platform_set_window_size(platform, WINDOW_SIZE, WINDOW_SIZE);
}

// After the main platform is shut down: a title longer than the window's buffer is cut at a whole
// character, invalid UTF-8 fails init cleanly, and init works again after that failure.
static void test_platform_init_titles(TestRun* run)
{
    char title[TEST_LONG_TITLE_REPEATS * 2 + 2] = {};
    for (uint32_t index = 0; index < TEST_LONG_TITLE_REPEATS; ++index)
    {
        memcpy(title + index * 2, "\xc3\xa9", 2);
    }
    title[TEST_LONG_TITLE_REPEATS * 2] = 'x';

    PlatformState platform = {};
    PlatformDescription description = { title, WINDOW_SIZE, WINDOW_SIZE };
    bool started = platform_init(&platform, description);
    wchar_t shown[TEST_LONG_TITLE_REPEATS * 2] = {};
    int length = started ? GetWindowTextW((HWND)platform.window_handle, shown,
                                          TEST_LONG_TITLE_REPEATS * 2) : 0;
    bool whole = length > 0 && length <= TEST_MAX_TITLE_UNITS;
    for (int index = 0; index < length; ++index)
    {
        whole = whole && shown[index] == TEST_TWO_BYTE_CHARACTER;
    }
    test_check(run, started && whole, "a long title is cut at a whole character");
    platform_shutdown(&platform);

    description.title = "\xff\xfe";
    started = platform_init(&platform, description);
    length = started ? GetWindowTextW((HWND)platform.window_handle, shown, 4) : 0;
    test_check(run, started && length > 0 && shown[0] == TEST_REPLACEMENT_CHARACTER,
               "a title that isn't UTF-8 shows replacement characters instead of failing");
    platform_shutdown(&platform);

    // The window class already taken makes init fail; it must undo itself so a later init works.
    WNDCLASSEXW taken = {};
    taken.cbSize = sizeof(taken);
    taken.lpfnWndProc = DefWindowProcW;
    taken.hInstance = GetModuleHandleW(nullptr);
    taken.lpszClassName = L"pizzabox_window_class";
    RegisterClassExW(&taken);
    log_info("The next error is expected: the test takes the platform's window class first");
    test_check(run, !platform_init(&platform, description), "init fails when it can't register");
    UnregisterClassW(L"pizzabox_window_class", taken.hInstance);

    description.title = nullptr;
    started = platform_init(&platform, description);
    test_check(run, started, "init works again after a failed init, with no title");
    platform_shutdown(&platform);
}

// Timing, the mouse wheel's notches, closing the window, waiting for messages, showing the
// window; and the renderer ignoring a minimized size, switching vsync and timing the GPU.
static void test_platform_lifecycle(TestRun* run, PlatformState* platform,
                                    RendererState* renderer)
{
    double started = platform_get_seconds(*platform);
    platform_get_delta_seconds(platform);
    Sleep(TEST_TIMER_SLEEP_MILLISECONDS);
    float delta = platform_get_delta_seconds(platform);
    test_check(run, delta > TEST_TIMER_LOW_SECONDS && delta < TEST_TIMER_HIGH_SECONDS &&
                    platform_get_seconds(*platform) > started,
               "the frame timer measures a 30 ms sleep, and time since start grows");

    HWND window = (HWND)platform->window_handle;
    PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
    PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
    PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, (WORD)(-WHEEL_DELTA)), 0);
    platform_poll_events(platform);
    float wheel = platform->input.mouse_wheel;
    platform_poll_events(platform);
    test_check(run, wheel == 1.0f && platform->input.mouse_wheel == 0.0f,
               "wheel notches add up over a poll and start again at 0");

    double before_wait = platform_get_seconds(*platform);
    PostMessageW(window, WM_NULL, 0, 0);
    platform_wait_for_events(platform);
    test_check(run, platform_get_seconds(*platform) - before_wait < TEST_WAIT_LIMIT_SECONDS,
               "waiting for events returns when a message arrives");

    test_check(run, !platform_should_quit(*platform), "the window isn't closing");
    SendMessageW(window, WM_CLOSE, 0, 0);
    test_check(run, platform_should_quit(*platform) && IsWindow(window),
               "closing the window asks the game to quit (the window stays until shutdown)");
    platform->quit_requested = false;

    platform_show_window(platform);
    test_check(run, IsWindowVisible(window) != FALSE, "the window shows when asked");
    ShowWindow(window, SW_HIDE);

    uint32_t problems = log_get_problem_count();
    test_check(run, renderer_resize(renderer, 0, WINDOW_SIZE) &&
                    renderer_resize(renderer, WINDOW_SIZE, 0) && test_red_rect_shows(renderer),
               "a minimized size (0) is ignored by the renderer");
    renderer_set_vsync(renderer, true);
    bool vsync_on = test_red_rect_shows(renderer);
    renderer_set_vsync(renderer, false);
    for (uint32_t frame = 0; frame < TEST_GPU_TIMING_FRAMES; ++frame)
    {
        renderer_wait_for_frame(renderer);
        renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
        renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
        renderer_end_frame(renderer);
    }
    test_check(run, vsync_on && test_red_rect_shows(renderer) &&
                    log_get_problem_count() == problems,
               "frames draw with vsync on and off, logging nothing");

    RendererGpuTime gpu = renderer_get_gpu_time(*renderer);
    if (!gpu.available)
    {
        log_info("This GPU gives no frame timings; the GPU time check is skipped");
    }
    test_check(run, !gpu.available ||
                    (gpu.milliseconds >= 0.0 &&
                     gpu.milliseconds < TEST_GPU_TIMING_LIMIT_MILLISECONDS),
               "GPU frame times, when the GPU gives them, are sensible");
}

// Random input messages with random parameters, mixed with random mode, cursor and text input
// changes. Afterwards the input state must still make sense, and losing focus must let go of
// everything.
static void test_message_storm(TestRun* run, PlatformState* platform)
{
    const UINT messages[] = { WM_KEYDOWN, WM_KEYUP, WM_SYSKEYDOWN, WM_SYSKEYUP, WM_CHAR,
                              WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_RBUTTONDOWN,
                              WM_RBUTTONUP, WM_MBUTTONDOWN, WM_MBUTTONUP, WM_XBUTTONDOWN,
                              WM_XBUTTONUP, WM_MOUSEWHEEL, WM_MOUSELEAVE, WM_SETFOCUS,
                              WM_KILLFOCUS, WM_ACTIVATEAPP, WM_DISPLAYCHANGE };
    const uint32_t message_count = sizeof(messages) / sizeof(messages[0]);
    HWND window = (HWND)platform->window_handle;
    uint64_t state = TEST_RANDOM_SEED;
    bool sane = true;
    uint32_t problems = log_get_problem_count();

    for (uint32_t round = 0; round < TEST_STORM_ROUNDS; ++round)
    {
        for (uint32_t index = 0; index < TEST_STORM_MESSAGES; ++index)
        {
            UINT message = messages[test_random(&state) % message_count];
            WPARAM wparam = (WPARAM)(test_random(&state) & 0xffffffff);
            LPARAM lparam = (LPARAM)(test_random(&state) & 0xffffffff);
            if (message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN ||
                message == WM_SYSKEYUP)
            {
                wparam &= 0xff;
            }
            PostMessageW(window, message, wparam, lparam);
        }

        switch (test_random(&state) % 8)
        {
            case 0:
                platform_set_text_input(platform, test_random(&state) % 2 == 0);
                break;

            case 1:
                platform_set_cursor_visible(platform, test_random(&state) % 2 == 0);
                break;

            case 2:
                platform_set_cursor_confined(platform, test_random(&state) % 2 == 0);
                break;

            case 3:
                platform_set_window_mode(platform, (PlatformWindowMode)(test_random(&state) % 2));
                break;

            default:
                break;
        }

        platform_poll_events(platform);
        const PlatformInput& input = platform->input;
        sane = sane && input.text_length < PLATFORM_TEXT_CAPACITY &&
               input.text[input.text_length] == 0 && strlen(input.text) == input.text_length;
    }

    platform_set_cursor_confined(platform, false);
    platform_set_cursor_visible(platform, true);
    platform_set_text_input(platform, false);
    platform_set_window_mode(platform, PlatformWindowMode::WINDOWED);
    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    bool all_up = true;
    for (bool down : platform->input.key_down)
    {
        all_up = all_up && !down;
    }
    for (bool down : platform->input.mouse_button_down)
    {
        all_up = all_up && !down;
    }
    ReleaseCapture();
    platform_poll_events(platform);
    ShowWindow(window, SW_HIDE);
    platform_set_window_size(platform, WINDOW_SIZE, WINDOW_SIZE);

    test_check(run, sane, "30000 random input messages leave the typed text well formed");
    test_check(run, all_up, "after the storm, losing focus lets go of every key and button");
    test_check(run, log_get_problem_count() == problems, "the storm logged no problem");
}

// Random bindings over random device states, many frames: every action's value stays in 0..1,
// it is down exactly when its value reaches the threshold, and pressed and released follow
// from the last frame.
static void test_action_chaos(TestRun* run)
{
    uint64_t state = TEST_RANDOM_SEED;
    InputState input = {};
    for (uint32_t index = 0; index < INPUT_MAX_BINDINGS; ++index)
    {
        uint32_t action = (uint32_t)(test_random(&state) % TEST_ACTION_CHAOS_ACTIONS);
        switch (test_random(&state) % 4)
        {
            case 0:
                input_bind_key(&input, action,
                               (PlatformKey)(test_random(&state) % PLATFORM_KEY_COUNT));
                break;

            case 1:
                input_bind_mouse_button(&input, action,
                                        (PlatformMouseButton)(test_random(&state) %
                                                              PLATFORM_MOUSE_BUTTON_COUNT));
                break;

            case 2:
                input_bind_gamepad_button(&input, action,
                                          (PlatformGamepadButton)(test_random(&state) %
                                                                  PLATFORM_GAMEPAD_BUTTON_COUNT));
                break;

            default:
                input_bind_gamepad_axis(&input, action,
                                        (PlatformGamepadAxis)(test_random(&state) %
                                                              PLATFORM_GAMEPAD_AXIS_COUNT),
                                        (test_random(&state) % 2 == 0) ? 1.0f : -1.0f);
                break;
        }
    }

    PlatformState platform = {};
    bool consistent = input.binding_count == INPUT_MAX_BINDINGS;
    bool was_down[TEST_ACTION_CHAOS_ACTIONS] = {};
    for (uint32_t frame = 0; frame < TEST_ACTION_CHAOS_FRAMES; ++frame)
    {
        // Each frame flips a few keys, buttons and gamepad values.
        for (uint32_t change = 0; change < 4; ++change)
        {
            uint32_t key = (uint32_t)(test_random(&state) % PLATFORM_KEY_COUNT);
            platform.input.key_down[key] = !platform.input.key_down[key];
            uint32_t button = (uint32_t)(test_random(&state) % PLATFORM_MOUSE_BUTTON_COUNT);
            platform.input.mouse_button_down[button] = test_random(&state) % 2 == 0;
            PlatformGamepad* pad = &platform.input.gamepads[test_random(&state) %
                                                            PLATFORM_GAMEPAD_COUNT];
            pad->connected = true;
            pad->button_down[test_random(&state) % PLATFORM_GAMEPAD_BUTTON_COUNT] =
                test_random(&state) % 2 == 0;
            pad->axis[test_random(&state) % PLATFORM_GAMEPAD_AXIS_COUNT] =
                test_random_float(&state, -1.0f, 1.0f);
        }
        platform.input.mouse_x = (int32_t)(test_random(&state) % 4);

        input_update(&input, platform);
        for (uint32_t action = 0; action < TEST_ACTION_CHAOS_ACTIONS; ++action)
        {
            float value = input_get_value(input, action);
            bool down = input_is_down(input, action);
            consistent = consistent && value >= 0.0f && value <= 1.0f &&
                         down == (value >= INPUT_PRESS_THRESHOLD) &&
                         input_is_pressed(input, action) == (down && !was_down[action]) &&
                         input_is_released(input, action) == (!down && was_down[action]);
            was_down[action] = down;
        }
    }

    test_check(run, consistent,
               "3000 frames of random input keep every action's value, down, pressed and "
               "released consistent");
}

// Sends a key message as Windows would for that key.
static void test_send_key(HWND window, WPARAM virtual_key, uint32_t scan_code, bool extended,
                          bool down)
{
    LPARAM lparam = (LPARAM)scan_code << TEST_SCAN_CODE_SHIFT;
    if (extended)
    {
        lparam |= TEST_EXTENDED_BIT;
    }

    SendMessageW(window, down ? WM_KEYDOWN : WM_KEYUP, virtual_key, lparam);
}

// Returns whether key is down and no other key is. A key past the last one checks that none is.
static bool test_only_key_down(const PlatformState& platform, PlatformKey key)
{
    for (uint32_t index = 0; index < PLATFORM_KEY_COUNT; ++index)
    {
        if (platform.input.key_down[index] != (index == (uint32_t)key))
        {
            return false;
        }
    }
    return true;
}

// Sends WM_DPICHANGED as Windows would, and returns whether the window took the suggested rect.
static bool test_dpi_changed(HWND window, UINT dpi, int32_t x, int32_t y, SIZE size)
{
    RECT suggested = { x, y, x + size.cx, y + size.cy };
    SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&suggested);

    RECT now = {};
    GetWindowRect(window, &now);
    return now.left == suggested.left && now.top == suggested.top &&
           now.right == suggested.right && now.bottom == suggested.bottom;
}

// Loads compiled shader bytecode from path and creates the shader. Returns handle 0 if the file
// is missing or the renderer refuses it.
static RendererShaderHandle test_create_shader(RendererState* renderer, const char* path)
{
    std::array<uint8_t, SHADER_FILE_MAX> bytecode = {};
    uint64_t size = 0;

    FILE* file = file_open(path, "rb");
    if (!file)
    {
        log_error("Test shader '%s' is missing; build.bat compiles it", path);
        return {};
    }

    size = fread(bytecode.data(), 1, bytecode.size(), file);
    if (fclose(file) != 0)
    {
        size = 0;
    }

    return renderer_create_shader(renderer, path, bytecode.data(), size);
}

static RendererRect test_square(int32_t column, int32_t row)
{
    return RendererRect{ (float)column * SQUARE_SIZE, (float)row * SQUARE_SIZE,
                         SQUARE_SIZE, SQUARE_SIZE };
}

static bool test_square_is(const uint8_t* pixels, int32_t column, int32_t row, TestColor color)
{
    int32_t size = (int32_t)SQUARE_SIZE;
    return test_pixel_is(pixels, column * size + SQUARE_CENTER, row * size + SQUARE_CENTER, color);
}

static bool test_pixel_is(const uint8_t* pixels, int32_t x, int32_t y, TestColor color)
{
    const uint8_t* pixel = pixels + (y * WINDOW_SIZE + x) * RGBA_BYTES_PER_PIXEL;
    return pixel[0] == color.red && pixel[1] == color.green && pixel[2] == color.blue;
}

// Draws with the default and custom shaders and reads the pixels back.
static void test_shader_pixels(TestRun* run, RendererState* renderer)
{
    RendererShaderHandle red = test_create_shader(renderer, RED_SHADER);
    RendererShaderHandle parameter = test_create_shader(renderer, PARAMETER_SHADER);
    RendererShaderHandle swizzle = test_create_shader(renderer, SWIZZLE_SHADER);
    test_check(run, red.value != 0 && parameter.value != 0 && swizzle.value != 0,
               "valid shaders compile");

    // Four 16x16 squares in the top row: default white, red shader, parameter shader set to
    // green, swizzle shader over a red rect (comes out blue).
    renderer_begin_frame(renderer, RendererColor{ 0.0f, 0.0f, 0.0f });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });

    renderer_set_shader(renderer, red);
    renderer_draw_rect(renderer, test_square(1, 0), RendererColor{ 1, 1, 1 });

    RendererShaderParameters green = {};
    green.values[1] = 1.0f;
    green.values[3] = 1.0f;
    renderer_set_shader(renderer, parameter);
    renderer_set_shader_parameters(renderer, green);
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 1, 1, 1 });

    renderer_set_shader(renderer, swizzle);
    renderer_draw_rect(renderer, test_square(3, 0), RendererColor{ 1, 0, 0 });

    // Back to the default: a red rect stays red.
    renderer_set_shader(renderer, RendererShaderHandle{});
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 1, 0, 0 });

    std::array<uint8_t, FRAME_BYTES> pixels = {};
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);

    test_check(run, captured && width == WINDOW_SIZE && height == WINDOW_SIZE,
               "the frame can be captured");
    if (!captured)
    {
        return;
    }

    TestColor white = { CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX };
    TestColor red_color = { CHANNEL_MAX, 0, 0 };
    TestColor green_color = { 0, CHANNEL_MAX, 0 };
    TestColor blue_color = { 0, 0, CHANNEL_MAX };
    TestColor black = { 0, 0, 0 };

    test_check(run, test_square_is(pixels.data(), 0, 0, white), "the default shader draws");
    test_check(run, test_square_is(pixels.data(), 1, 0, red_color), "a custom shader draws");
    test_check(run, test_square_is(pixels.data(), 2, 0, green_color),
               "shader parameters reach the shader");
    test_check(run, test_square_is(pixels.data(), 3, 0, blue_color),
               "a custom shader can use sample_slot and the vertex color");
    test_check(run, test_square_is(pixels.data(), 0, 1, red_color),
               "setting handle 0 goes back to the default shader");
    test_check(run, test_square_is(pixels.data(), 2, 2, black), "nothing draws outside");

    renderer_destroy_shader(renderer, swizzle);
    renderer_destroy_shader(renderer, parameter);
    renderer_destroy_shader(renderer, red);
}

// Shader and parameter changes split batches; repeating the same state must not.
static void test_shader_batching(TestRun* run, RendererState* renderer)
{
    RendererShaderHandle red = test_create_shader(renderer, RED_SHADER);
    RendererRect rect = { 0, 0, 1, 1 };
    RendererColor white = { 1, 1, 1 };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader(renderer, red);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader(renderer, red);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader(renderer, RendererShaderHandle{});
    renderer_draw_rect(renderer, rect, white);
    renderer_end_frame(renderer);

    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 4 && stats.draw_calls == 3,
               "a shader change starts a new draw, setting the same shader doesn't");

    RendererShaderParameters first = {};
    first.values[0] = 1.0f;
    RendererShaderParameters second = {};
    second.values[0] = 2.0f;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, red);
    renderer_set_shader_parameters(renderer, first);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader_parameters(renderer, first);
    renderer_draw_rect(renderer, rect, white);
    renderer_set_shader_parameters(renderer, second);
    renderer_draw_rect(renderer, rect, white);
    renderer_end_frame(renderer);

    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 2,
               "new parameters start a new draw, the same ones don't");

    // Each frame starts on the default shader.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, rect, white);
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);
    test_check(run, captured && test_pixel_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX }),
               "a frame starts with the default shader");

    renderer_destroy_shader(renderer, red);
}

static void test_shader_lifetime(TestRun* run, RendererState* renderer)
{
    log_info("The next shader errors are expected: the test passes bad bytecode on purpose");
    RendererShaderHandle garbage = renderer_create_shader(renderer, "garbage", GARBAGE_BYTECODE,
                                                          sizeof(GARBAGE_BYTECODE));
    test_check(run, garbage.value == 0, "bytes that aren't shader bytecode return handle 0");

    RendererShaderHandle empty = renderer_create_shader(renderer, "empty", GARBAGE_BYTECODE, 0);
    test_check(run, empty.value == 0, "empty bytecode returns handle 0");

    // A destroyed shader's handle falls back to the default, even after its slot is reused.
    RendererShaderHandle first = test_create_shader(renderer, RED_SHADER);
    renderer_destroy_shader(renderer, first);
    RendererShaderHandle second = test_create_shader(renderer, PARAMETER_SHADER);
    test_check(run, second.value != 0 && second.value != first.value,
               "a reused shader slot gets a new handle");

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, first);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);
    test_check(run, captured && test_square_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX }),
               "a stale shader handle draws with the default shader");

    // Destroying the shader in use draws what was recorded with it first.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, second);
    renderer_draw_rect(renderer, RendererRect{ 0, 0, 1, 1 }, RendererColor{ 1, 1, 1 });
    renderer_destroy_shader(renderer, second);
    renderer_draw_rect(renderer, RendererRect{ 0, 0, 1, 1 }, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);

    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 2 && stats.draw_calls == 2,
               "destroying the shader in use flushes its quads first");

    bool all_created = true;
    for (uint32_t index = 0; index < MANY_SHADERS; ++index)
    {
        RendererShaderHandle shader = test_create_shader(renderer, RED_SHADER);
        all_created = all_created && shader.value != 0;
        renderer_destroy_shader(renderer, shader);
    }
    test_check(run, all_created, "destroyed shaders free their slots");

    renderer_destroy_shader(renderer, RendererShaderHandle{});
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(), &width, &height);
    renderer_end_frame(renderer);
    test_check(run, captured && test_square_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, CHANNEL_MAX, CHANNEL_MAX }),
               "the default shader can't be destroyed");
}

static void test_shipped_shaders(TestRun* run, RendererState* renderer)
{
    for (const char* path : SHIPPED_SHADERS)
    {
        RendererShaderHandle shader = test_create_shader(renderer, path);
        test_check(run, shader.value != 0, "a shipped shader loads");
        renderer_destroy_shader(renderer, shader);
    }
}

// Captures the frame so far and ends the frame. Returns false if the capture failed.
static bool test_capture(RendererState* renderer, uint8_t* pixels, uint64_t capacity)
{
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels, capacity, &width, &height);
    renderer_end_frame(renderer);
    return captured;
}

static void test_camera_drawing(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    // Zoom 1: the camera's spot is the center of the 64x64 view, game pixel 32.
    RendererCamera camera = { CAMERA_SPOT, CAMERA_SPOT, 1.0f };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, camera);
    RendererRect spot_square = { CAMERA_SPOT, CAMERA_SPOT, SQUARE_SIZE, SQUARE_SIZE };
    renderer_draw_rect(renderer, spot_square, RendererColor{ 1, 0, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 2, 2, red),
               "the camera's spot is drawn at the center of the view");
    test_check(run, captured && test_square_is(pixels.data(), 1, 1, black),
               "nothing else moves into view");

    // Zoom 2: an 8x8 world rect covers 16x16 game pixels; a rect half a square up-left of the spot
    // lands one square up-left. Screen space afterwards ignores the camera.
    RendererCamera zoomed = { CAMERA_SPOT, CAMERA_SPOT, CAMERA_ZOOM };
    float world_square = SQUARE_SIZE / CAMERA_ZOOM;
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, zoomed);
    float before_spot = CAMERA_SPOT - world_square;
    RendererRect at_spot = { CAMERA_SPOT, CAMERA_SPOT, world_square, world_square };
    RendererRect before = { before_spot, before_spot, world_square, world_square };
    renderer_draw_rect(renderer, at_spot, RendererColor{ 1, 0, 0 });
    renderer_draw_rect(renderer, before, RendererColor{ 0, 1, 0 });
    renderer_set_screen_space(renderer);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 2, 2, red), "zoom scales the world");
    test_check(run, captured && test_square_is(pixels.data(), 1, 1, green),
               "zoom keeps the camera's spot centered");
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green),
               "screen space ignores the camera");
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, black),
               "zoomed rects don't spill");

    // A new frame starts in screen space, even after a frame that ended with a camera set.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, zoomed);
    renderer_end_frame(renderer);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red),
               "a frame starts in screen space");

    // A camera change starts a new draw; setting the same camera again doesn't.
    RendererRect rect = { 0, 0, 1, 1 };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, rect, RendererColor{ 1, 1, 1 });
    renderer_set_camera(renderer, camera);
    renderer_draw_rect(renderer, rect, RendererColor{ 1, 1, 1 });
    renderer_set_camera(renderer, camera);
    renderer_draw_rect(renderer, rect, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 2,
               "a camera change starts a new draw, the same camera doesn't");
}

static void test_camera_math(TestRun* run)
{
    RendererCamera camera = { CAMERA_SPOT, CAMERA_SPOT, CAMERA_ZOOM };
    float half_view = (float)WINDOW_SIZE / CAMERA_ZOOM / 2.0f;

    RendererRect view = camera_get_view(camera, WINDOW_SIZE, WINDOW_SIZE);
    test_check(run, view.x == CAMERA_SPOT - half_view && view.y == CAMERA_SPOT - half_view &&
                        view.width == 2.0f * half_view && view.height == 2.0f * half_view,
               "the view is the world area the camera shows");

    RendererPoint corner = camera_game_to_world(camera, WINDOW_SIZE, WINDOW_SIZE,
                                                RendererPoint{ 0.0f, 0.0f });
    test_check(run, corner.x == view.x && corner.y == view.y,
               "game pixel 0,0 is the view's top-left in the world");

    RendererPoint world = { CAMERA_SPOT + 3.0f, CAMERA_SPOT - 5.0f };
    RendererPoint round_trip = camera_game_to_world(
        camera, WINDOW_SIZE, WINDOW_SIZE, camera_world_to_game(camera, WINDOW_SIZE, WINDOW_SIZE,
                                                               world));
    test_check(run, round_trip.x == world.x && round_trip.y == world.y,
               "world to game and back is the same point");

    RendererRect inside = { CAMERA_SPOT, CAMERA_SPOT, 1.0f, 1.0f };
    RendererRect edge = { view.x - 1.0f, view.y - 1.0f, 2.0f, 2.0f };
    RendererRect outside = { view.x + view.width, CAMERA_SPOT, 1.0f, 1.0f };
    test_check(run, camera_is_visible(camera, WINDOW_SIZE, WINDOW_SIZE, inside),
               "a rect in the view is visible");
    test_check(run, camera_is_visible(camera, WINDOW_SIZE, WINDOW_SIZE, edge),
               "a rect crossing the view's edge is visible");
    test_check(run, !camera_is_visible(camera, WINDOW_SIZE, WINDOW_SIZE, outside),
               "a rect just past the view is not visible");
}

// Restarts the renderer with a fixed 32x24 game resolution in the 64x64 window.
static void test_fixed_game_resolution(TestRun* run,
                                       RendererState* renderer,
                                       const PlatformState& platform)
{
    RendererPoint window_point = { 10.0f, 10.0f };
    RendererPoint same = renderer_window_to_game(*renderer, window_point);
    test_check(run, same.x == window_point.x && same.y == window_point.y,
               "without a fixed resolution, window and game pixels are the same");

    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.game_width = FIXED_GAME_WIDTH;
    description.game_height = FIXED_GAME_HEIGHT;

    bool started = renderer_init(renderer, description);
    test_check(run, started, "the renderer starts with a fixed game resolution");
    if (!started)
    {
        return;
    }

    int32_t game_width = 0;
    int32_t game_height = 0;
    renderer_get_game_size(*renderer, &game_width, &game_height);
    test_check(run, game_width == FIXED_GAME_WIDTH && game_height == FIXED_GAME_HEIGHT,
               "the game size is the fixed resolution");

    // The game draws in game pixels; the capture is at game resolution.
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);

    test_check(run, captured && width == FIXED_GAME_WIDTH && height == FIXED_GAME_HEIGHT,
               "the capture is at game resolution");
    const uint8_t* red_pixel = pixels.data() + (SQUARE_CENTER * FIXED_GAME_WIDTH + SQUARE_CENTER) *
                                                   RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && red_pixel[0] == CHANNEL_MAX && red_pixel[1] == 0,
               "drawing goes into the game image");

    // The end-of-frame copy into the window reads the game image; it must not be refused as a
    // draw of the image into itself (which once left the window blank, logging a warning).
    uint32_t problems = log_get_problem_count();
    for (uint32_t frame = 0; frame < 3; ++frame)
    {
        renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
        renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
        renderer_end_frame(renderer);
    }
    test_check(run, log_get_problem_count() == problems,
               "frames with a fixed game size log no problem (the window copy isn't refused)");
    test_check(run, test_window_shows_red(platform, renderer),
               "the window itself shows the scaled game image");

    // 32x24 scaled by 2 is 64x48, centered with 8 pixels above and below.
    RendererPoint bar_end = { 0.0f, FIXED_GAME_BAR };
    RendererPoint top_left = renderer_window_to_game(*renderer, bar_end);
    RendererPoint inside = renderer_window_to_game(*renderer, RendererPoint{ 10.0f, 30.0f });
    test_check(run, top_left.x == 0.0f && top_left.y == 0.0f,
               "the top-left of the scaled image is game pixel 0,0");
    test_check(run, inside.x == 10.0f / FIXED_GAME_SCALE &&
                        inside.y == (30.0f - FIXED_GAME_BAR) / FIXED_GAME_SCALE,
               "window positions convert to game pixels");
}

static void test_sprites(TestRun* run, RendererState* renderer)
{
    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureDescription down_description = { 1, 2, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);
    RendererTextureHandle down = renderer_create_texture(renderer, down_description);

    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    // Top row: the plain texture (2 squares wide), then the same flipped left-right.
    // Second row: the 1x2 texture flipped upside down (green on top).
    RendererSprite plain = {};
    plain.texture = across;
    plain.rect = RendererRect{ 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE };

    RendererSprite flipped = plain;
    flipped.rect.x = 2 * SQUARE_SIZE;
    flipped.flip_x = true;

    RendererSprite upside_down = {};
    upside_down.texture = down;
    upside_down.rect = RendererRect{ 0, SQUARE_SIZE, SQUARE_SIZE, 2 * SQUARE_SIZE };
    upside_down.flip_y = true;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, plain);
    renderer_draw_sprite(renderer, flipped);
    renderer_draw_sprite(renderer, upside_down);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green),
               "a sprite with no source draws the whole texture");
    test_check(run, captured && test_square_is(pixels.data(), 2, 0, green) &&
                        test_square_is(pixels.data(), 3, 0, red),
               "flip_x mirrors left-right");
    test_check(run, captured && test_square_is(pixels.data(), 0, 1, green) &&
                        test_square_is(pixels.data(), 0, 2, red),
               "flip_y mirrors upside down");

    // A quarter turn clockwise around its center (game pixel 32, 32): the 2x1 sprite stands up
    // with its left (red) end on top.
    RendererSprite turned = {};
    turned.texture = across;
    turned.rect = RendererRect{ SQUARE_SIZE, 1.5f * SQUARE_SIZE, 2 * SQUARE_SIZE, SQUARE_SIZE };
    turned.rotation = QUARTER_TURN;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, turned);
    captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t center = WINDOW_SIZE / 2;
    int32_t quarter = (int32_t)SQUARE_SIZE / 2;
    test_check(run, captured && test_pixel_is(pixels.data(), center, center - quarter, red),
               "a quarter turn clockwise puts the left end on top");
    test_check(run, captured && test_pixel_is(pixels.data(), center, center + quarter, green),
               "a quarter turn clockwise puts the right end at the bottom");
    test_check(run, captured && test_pixel_is(pixels.data(), center - (int32_t)SQUARE_SIZE + 2,
                                              center, black),
               "the turned sprite no longer covers its old width");

    // A half turn around the top-left corner swings the square up and to the left of it.
    RendererSprite swung = {};
    swung.texture = across;
    swung.rect = RendererRect{ 2 * SQUARE_SIZE, 2 * SQUARE_SIZE, SQUARE_SIZE, SQUARE_SIZE };
    swung.rotation = HALF_TURN;
    swung.pivot = RendererPoint{ 0.0f, 0.0f };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, swung);
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && !test_square_is(pixels.data(), 1, 1, black) &&
                        test_square_is(pixels.data(), 2, 2, black),
               "the pivot is the center of rotation");

    // Plain, flipped and rotated sprites and a rect share one draw.
    RendererSprite batch_plain = {};
    batch_plain.texture = across;
    batch_plain.rect = test_square(0, 0);
    RendererSprite batch_flipped = batch_plain;
    batch_flipped.flip_x = true;
    batch_flipped.flip_y = true;
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, batch_plain);
    renderer_draw_sprite(renderer, batch_flipped);
    renderer_draw_sprite(renderer, swung);
    renderer_draw_rect(renderer, test_square(3, 3), RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 4 && stats.draw_calls == 1,
               "flipped and rotated sprites batch with each other and with rects");

    renderer_destroy_texture(renderer, down);
    renderer_destroy_texture(renderer, across);
}

static bool test_pixel_near(const uint8_t* pixels, int32_t x, int32_t y,
                            float red, float green, float blue)
{
    const uint8_t* pixel = pixels + (y * WINDOW_SIZE + x) * RGBA_BYTES_PER_PIXEL;
    float expected[] = { red, green, blue };
    for (uint32_t channel = 0; channel < RGB_CHANNELS; ++channel)
    {
        int32_t wanted = (int32_t)(expected[channel] * CHANNEL_SCALE + ROUND_UP);
        int32_t difference = (int32_t)pixel[channel] - wanted;
        if (difference > BLEND_TOLERANCE || difference < -BLEND_TOLERANCE)
        {
            return false;
        }
    }

    return true;
}

// Each square is drawn over mid grey with one blend mode; the expected results are worked out
// from the blend formulas.
static void test_blend_modes(TestRun* run, RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererColor grey = { BLEND_GREY, BLEND_GREY, BLEND_GREY };

    renderer_begin_frame(renderer, grey);

    // ALPHA, half see-through red: halfway between grey and red.
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0, 0.5f });

    // ADDITIVE red at full and half alpha: grey plus red, grey plus half red.
    renderer_set_blend_mode(renderer, RendererBlendMode::ADDITIVE);
    renderer_draw_rect(renderer, test_square(1, 0), RendererColor{ 0.5f, 0, 0, 1 });
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 1, 0, 0, 0.25f });

    // MULTIPLY: by (0.5, 1, 1); by black at alpha 0 (no change); by black at half alpha.
    renderer_set_blend_mode(renderer, RendererBlendMode::MULTIPLY);
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 0.5f, 1, 1, 1 });
    renderer_draw_rect(renderer, test_square(1, 1), RendererColor{ 0, 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(2, 1), RendererColor{ 0, 0, 0, 0.5f });

    // A custom shader under MULTIPLY still gets the see-through fix.
    RendererShaderHandle swizzle = test_create_shader(renderer, SWIZZLE_SHADER);
    renderer_set_shader(renderer, swizzle);
    renderer_draw_rect(renderer, test_square(3, 1), RendererColor{ 0, 0, 0, 0 });
    renderer_set_shader(renderer, RendererShaderHandle{});

    // Back to ALPHA: opaque blue replaces the grey.
    renderer_set_blend_mode(renderer, RendererBlendMode::ALPHA);
    renderer_draw_rect(renderer, test_square(0, 2), RendererColor{ 0, 0, 1 });

    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);

    int32_t c = SQUARE_CENTER;
    int32_t s = (int32_t)SQUARE_SIZE;
    test_check(run, captured && test_pixel_near(pixels.data(), c, c, 0.75f, 0.25f, 0.25f),
               "ALPHA blends halfway at half alpha");
    test_check(run, captured && test_pixel_near(pixels.data(), s + c, c, 1.0f, 0.5f, 0.5f),
               "ADDITIVE adds the color");
    test_check(run, captured && test_pixel_near(pixels.data(), 2 * s + c, c, 0.75f, 0.5f, 0.5f),
               "ADDITIVE scales the color by alpha");
    test_check(run, captured && test_pixel_near(pixels.data(), c, s + c, 0.25f, 0.5f, 0.5f),
               "MULTIPLY multiplies by the color");
    test_check(run, captured && test_pixel_near(pixels.data(), s + c, s + c, 0.5f, 0.5f, 0.5f),
               "MULTIPLY with alpha 0 changes nothing");
    test_check(run, captured && test_pixel_near(pixels.data(), 2 * s + c, s + c,
                                                0.25f, 0.25f, 0.25f),
               "MULTIPLY scales the darkening by alpha");
    test_check(run, captured && test_pixel_near(pixels.data(), 3 * s + c, s + c,
                                                0.5f, 0.5f, 0.5f),
               "custom shaders get the MULTIPLY see-through fix");
    test_check(run, captured && test_pixel_near(pixels.data(), c, 2 * s + c, 0.0f, 0.0f, 1.0f),
               "setting ALPHA again draws normally");

    // ALPHA, ADDITIVE, MULTIPLY, MULTIPLY with the custom shader, back to default shader, ALPHA.
    test_check(run, stats.draw_calls == 5,
               "a blend mode change starts a new draw, the same mode doesn't");

    // A new frame starts with ALPHA, even after a frame that ended in ADDITIVE.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_blend_mode(renderer, RendererBlendMode::ADDITIVE);
    renderer_end_frame(renderer);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0, 0.5f });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_pixel_near(pixels.data(), c, c, 0.5f, 0.0f, 0.0f),
               "a frame starts with ALPHA blending");

    renderer_destroy_shader(renderer, swizzle);
}

static void test_scissor(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererRect everything = { 0, 0, (float)WINDOW_SIZE, (float)WINDOW_SIZE };

    // A rect over the whole screen, cut down to one square.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_scissor(renderer, test_square(1, 1));
    renderer_draw_rect(renderer, everything, RendererColor{ 1, 0, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 1, 1, red),
               "drawing shows inside the scissor");
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, black) &&
                        test_square_is(pixels.data(), 2, 1, black) &&
                        test_square_is(pixels.data(), 1, 2, black),
               "drawing is cut off outside the scissor");
    int32_t edge = (int32_t)SQUARE_SIZE;
    test_check(run, captured && test_pixel_is(pixels.data(), edge, edge, red) &&
                        test_pixel_is(pixels.data(), edge - 1, edge, black) &&
                        test_pixel_is(pixels.data(), 2 * edge - 1, edge, red) &&
                        test_pixel_is(pixels.data(), 2 * edge, edge, black),
               "the scissor's edges are exact pixels");

    // The scissor stays in screen space under a camera; a rotated sprite is cut too; clearing
    // it lets drawing through again.
    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);
    RendererSprite turned = {};
    turned.texture = across;
    turned.rect = RendererRect{ 0, (float)WINDOW_SIZE / 2 - SQUARE_SIZE,
                                (float)WINDOW_SIZE, 2 * SQUARE_SIZE };
    turned.rotation = QUARTER_TURN;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, RendererCamera{ CAMERA_SPOT, CAMERA_SPOT, CAMERA_ZOOM });
    renderer_set_scissor(renderer, test_square(0, 0));
    renderer_draw_rect(renderer, RendererRect{ CAMERA_SPOT - 100, CAMERA_SPOT - 100, 200, 200 },
                       RendererColor{ 1, 0, 0 });
    renderer_set_screen_space(renderer);
    renderer_set_scissor(renderer, test_square(2, 0));
    renderer_draw_sprite(renderer, turned);
    renderer_clear_scissor(renderer);
    renderer_draw_rect(renderer, test_square(3, 3), RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 1, black),
               "the scissor is in screen space whatever the camera");
    test_check(run, captured && test_square_is(pixels.data(), 2, 0, red) &&
                        test_square_is(pixels.data(), 2, 3, black),
               "a rotated sprite is cut by the scissor too");
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, green),
               "clearing the scissor draws everywhere again");

    // An empty scissor cuts everything; one partly off screen is clamped to it.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_scissor(renderer, RendererRect{ 10, 10, 0, 0 });
    renderer_draw_rect(renderer, everything, RendererColor{ 1, 0, 0 });
    float off_screen = 100.0f;
    renderer_set_scissor(renderer, RendererRect{ -off_screen, -off_screen,
                                                 off_screen + SQUARE_SIZE,
                                                 off_screen + SQUARE_SIZE });
    renderer_draw_rect(renderer, everything, RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green) &&
                        test_square_is(pixels.data(), 1, 1, black),
               "an empty scissor cuts everything, an off-screen one is clamped");

    // Changing the scissor starts a new draw; setting the same one or clearing twice doesn't.
    RendererRect tiny = { 0, 0, 1, 1 };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_set_scissor(renderer, test_square(0, 0));
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_set_scissor(renderer, test_square(0, 0));
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_clear_scissor(renderer);
    renderer_clear_scissor(renderer);
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 4 && stats.draw_calls == 3,
               "a scissor change starts a new draw, the same scissor doesn't");

    // A new frame starts with no scissor, even after a frame that ended with one set.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_scissor(renderer, test_square(0, 0));
    renderer_end_frame(renderer);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, everything, RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, red),
               "a frame starts with no scissor");

    renderer_destroy_texture(renderer, across);
}

static void test_render_targets(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor blue = { 0, 0, CHANNEL_MAX };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererRect whole_target = { 0, 0, (float)TARGET_SIZE, (float)TARGET_SIZE };

    RendererTextureHandle target = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                 TARGET_SIZE);
    test_check(run, target.value != 0, "a render target can be created");

    // Draw into the target (blue with a red top-left square), then draw the target on screen.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0, 0, 1 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_texture(renderer, target, whole_target);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, blue) &&
                        test_square_is(pixels.data(), 1, 1, blue),
               "what is drawn into a target shows when the target is drawn");
    test_check(run, captured && test_square_is(pixels.data(), 2, 0, black) &&
                        test_square_is(pixels.data(), 0, 2, black),
               "drawing into a target doesn't touch the game image");

    // The target keeps its contents into the next frame; scaled up, each target square covers
    // two screen squares.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, target, RendererRect{ 0, 0, 2 * (float)TARGET_SIZE,
                                                          2 * (float)TARGET_SIZE });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 1, 1, red) &&
                        test_square_is(pixels.data(), 2, 2, blue),
               "a target keeps its contents across frames");

    // Inside a target, the camera centers on the target's size and the scissor is in its pixels.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0, 0, 0, 1 });
    renderer_set_camera(renderer, RendererCamera{ CAMERA_SPOT, CAMERA_SPOT, 1.0f });
    RendererRect spot = { CAMERA_SPOT, CAMERA_SPOT, SQUARE_SIZE, SQUARE_SIZE };
    renderer_draw_rect(renderer, spot, RendererColor{ 1, 0, 0 });
    renderer_set_screen_space(renderer);
    renderer_set_scissor(renderer, test_square(1, 0));
    renderer_draw_rect(renderer, whole_target, RendererColor{ 0, 1, 0 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_texture(renderer, target, whole_target);
    renderer_draw_rect(renderer, test_square(3, 3), RendererColor{ 0, 0, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, captured && test_square_is(pixels.data(), 1, 1, red),
               "the camera in a target centers on the target");
    test_check(run, captured && test_square_is(pixels.data(), 1, 0, green) &&
                        test_square_is(pixels.data(), 0, 0, black),
               "the scissor in a target is in the target's pixels");
    test_check(run, captured && test_square_is(pixels.data(), 3, 3, blue),
               "going back to the game image resets the scissor");

    // A target can't be drawn into itself; the draw is skipped.
    log_info("The next warning is expected: the test draws a render target into itself");
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_draw_texture(renderer, target, whole_target);
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 0, "drawing a target into itself is skipped");

    // See-through drawing into a transparent target comes out premultiplied: PREMULTIPLIED_ALPHA
    // shows it at its real strength, ALPHA would darken it to a quarter.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0, 0, 0, 0 });
    renderer_draw_rect(renderer, whole_target, RendererColor{ 1, 0, 0, 0.5f });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_set_blend_mode(renderer, RendererBlendMode::PREMULTIPLIED_ALPHA);
    renderer_draw_texture(renderer, target, whole_target);
    renderer_set_blend_mode(renderer, RendererBlendMode::ALPHA);
    RendererRect beside = { (float)TARGET_SIZE, 0, (float)TARGET_SIZE, (float)TARGET_SIZE };
    renderer_draw_texture(renderer, target, beside);
    captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t c = SQUARE_CENTER;
    test_check(run, captured && test_pixel_near(pixels.data(), c, c, 0.5f, 0.0f, 0.0f),
               "PREMULTIPLIED_ALPHA draws a see-through target at its real strength");
    test_check(run, captured && test_pixel_near(pixels.data(), TARGET_SIZE + c, c,
                                                0.25f, 0.0f, 0.0f),
               "ALPHA on a see-through target would darken it");

    // Destroying the current target sends later draws back to the game image.
    RendererTextureHandle doomed = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                 TARGET_SIZE);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, doomed);
    renderer_destroy_texture(renderer, doomed);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 0, 1, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green),
               "destroying the current target goes back to the game image");

    // A normal texture can't be a target, and a new frame starts on the game image.
    log_info("The next error is expected: the test sets a normal texture as the target");
    RendererTextureDescription plain_description = { 1, 1, &TEST_PIXEL };
    RendererTextureHandle plain = renderer_create_texture(renderer, plain_description);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, plain);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red),
               "a normal texture is refused as a target");
    renderer_destroy_texture(renderer, plain);

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, target);
    renderer_end_frame(renderer);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 0, 0, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, blue),
               "a frame starts on the game image");

    // Switching targets starts a new draw.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    renderer_set_render_target(renderer, target);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 3,
               "switching targets starts a new draw");

    renderer_destroy_texture(renderer, target);
}

static void test_smooth_textures(TestRun* run, RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    // The 2x1 red/green texture stretched to 64x16, once PIXEL and once SMOOTH.
    RendererTextureDescription crisp_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureDescription smooth_description = { 2, 1, RED_GREEN_PIXELS };
    smooth_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle crisp = renderer_create_texture(renderer, crisp_description);
    RendererTextureHandle smooth = renderer_create_texture(renderer, smooth_description);
    test_check(run, crisp.value != 0 && smooth.value != 0, "PIXEL and SMOOTH textures create");

    float half = (float)WINDOW_SIZE / 2.0f;
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, crisp, RendererRect{ 0, 0, (float)WINDOW_SIZE, SQUARE_SIZE });
    renderer_draw_texture(renderer, smooth,
                          RendererRect{ 0, SQUARE_SIZE, (float)WINDOW_SIZE, SQUARE_SIZE });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t middle = (int32_t)half;
    int32_t crisp_row = SQUARE_CENTER;
    int32_t smooth_row = (int32_t)SQUARE_SIZE + SQUARE_CENTER;
    test_check(run, captured && test_pixel_is(pixels.data(), middle - 1, crisp_row,
                                              TestColor{ CHANNEL_MAX, 0, 0 }) &&
                        test_pixel_is(pixels.data(), middle, crisp_row,
                                      TestColor{ 0, CHANNEL_MAX, 0 }),
               "a PIXEL texture keeps a hard edge when stretched");

    int32_t blend_index = smooth_row * WINDOW_SIZE + middle;
    const uint8_t* blend = pixels.data() + blend_index * RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && blend[0] > MIDDLE_LOW && blend[0] < MIDDLE_HIGH &&
                        blend[1] > MIDDLE_LOW && blend[1] < MIDDLE_HIGH,
               "a SMOOTH texture blends between texels when stretched");
    test_check(run, captured && test_pixel_is(pixels.data(), 0, smooth_row,
                                              TestColor{ CHANNEL_MAX, 0, 0 }),
               "a SMOOTH texture keeps its own colors away from the blend");

    // Red beside see-through white, SMOOTH, stretched over black: the edge fades red to black
    // with no pale fringe (green and blue stay near 0).
    RendererTextureDescription edge_description = { 2, 1, RED_CLEAR_PIXELS };
    edge_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle edge = renderer_create_texture(renderer, edge_description);

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, edge, RendererRect{ 0, 0, (float)WINDOW_SIZE, SQUARE_SIZE });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    const uint8_t* fringe = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + middle) *
                                                RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && fringe[0] > MIDDLE_LOW && fringe[1] < FRINGE_LIMIT &&
                        fringe[2] < FRINGE_LIMIT,
               "SMOOTH textures fade see-through edges without a pale fringe");

    // A 1-texel checkerboard drawn 8 times smaller: mipmaps average it to grey; PIXEL picks
    // single texels, pure black or white.
    std::array<uint32_t, CHECKER_SIZE * CHECKER_SIZE> checker = {};
    for (int32_t y = 0; y < CHECKER_SIZE; ++y)
    {
        for (int32_t x = 0; x < CHECKER_SIZE; ++x)
        {
            checker[y * CHECKER_SIZE + x] = ((x + y) % 2 == 0) ? BLACK_PIXEL : WHITE_OPAQUE_PIXEL;
        }
    }

    RendererTextureDescription checker_description = { CHECKER_SIZE, CHECKER_SIZE,
                                                       checker.data() };
    RendererTextureHandle checker_crisp = renderer_create_texture(renderer, checker_description);
    checker_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle checker_smooth = renderer_create_texture(renderer, checker_description);

    float tiny = (float)CHECKER_DRAWN_SIZE;
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, checker_crisp, RendererRect{ 0, 0, tiny, tiny });
    renderer_draw_texture(renderer, checker_smooth, RendererRect{ tiny, 0, tiny, tiny });
    captured = test_capture(renderer, pixels.data(), pixels.size());

    const uint8_t* picked = pixels.data() + (2 * WINDOW_SIZE + 2) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* averaged = pixels.data() + (2 * WINDOW_SIZE + CHECKER_DRAWN_SIZE + 2) *
                                                  RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && (picked[0] == 0 || picked[0] == CHANNEL_MAX),
               "a PIXEL texture drawn small shows single texels");
    test_check(run, captured && averaged[0] > MIDDLE_LOW && averaged[0] < MIDDLE_HIGH,
               "a SMOOTH texture drawn small is averaged by its mipmaps");

    // PIXEL and SMOOTH textures batch together.
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.draw_calls == 1, "PIXEL and SMOOTH textures share a draw");

    renderer_destroy_texture(renderer, checker_smooth);
    renderer_destroy_texture(renderer, checker_crisp);
    renderer_destroy_texture(renderer, edge);
    renderer_destroy_texture(renderer, smooth);
    renderer_destroy_texture(renderer, crisp);
}

// Restarts the renderer with a 48x24 game in FIT mode: it scales by 4/3 to fill the width.
static void test_fit_scaling(TestRun* run, RendererState* renderer, const PlatformState& platform)
{
    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.game_width = FIT_GAME_WIDTH;
    description.game_height = FIT_GAME_HEIGHT;
    description.scale_mode = RendererScaleMode::FIT;

    bool started = renderer_init(renderer, description);
    test_check(run, started, "the renderer starts in FIT mode");
    if (!started)
    {
        return;
    }

    RendererPoint top_left = renderer_window_to_game(*renderer, RendererPoint{ 0.0f, FIT_BAR });
    RendererPoint bottom_right = renderer_window_to_game(
        *renderer, RendererPoint{ (float)WINDOW_SIZE, FIT_BAR + FIT_GAME_HEIGHT * FIT_SCALE });
    test_check(run, top_left.x == 0.0f && top_left.y == 0.0f,
               "FIT puts the game image's corner at the top of the bars");
    test_check(run, bottom_right.x == (float)FIT_GAME_WIDTH &&
                        bottom_right.y == (float)FIT_GAME_HEIGHT,
               "FIT scales the game image to fill the window's width");

    bool shown = test_window_shows_red(platform, renderer);
    test_check(run, !renderer_is_device_lost(*renderer) && shown, "FIT frames reach the window");
}

static void test_shader_textures(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor blue = { 0, 0, CHANNEL_MAX };
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    RendererShaderHandle mask_shader = test_create_shader(renderer, MASK_SHADER);
    RendererShaderHandle show_shader = test_create_shader(renderer, SHADER_TEXTURE_SHADER);
    RendererTextureDescription mask_description = { 2, 1, WHITE_BLACK_PIXELS };
    RendererTextureHandle mask = renderer_create_texture(renderer, mask_description);
    test_check(run, mask_shader.value != 0 && show_shader.value != 0 && mask.value != 0,
               "shader texture test assets load");

    // A red rect two squares wide, cut by the mask: the left square stays, the right is cut.
    RendererRect two_squares = { 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 1 });
    renderer_set_shader(renderer, mask_shader);
    renderer_set_shader_textures(renderer, &mask, 1);
    renderer_draw_rect(renderer, two_squares, RendererColor{ 1, 0, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, blue),
               "a shader can mask with a shader texture");

    // Shader texture 1, SMOOTH red beside see-through white, shown directly: a fringe-free fade.
    RendererTextureDescription edge_description = { 2, 1, RED_CLEAR_PIXELS };
    edge_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle edge = renderer_create_texture(renderer, edge_description);
    RendererTextureHandle second_only[] = { RendererTextureHandle{}, edge };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, show_shader);
    renderer_set_shader_textures(renderer, second_only, 2);
    renderer_draw_rect(renderer, RendererRect{ 0, 0, (float)WINDOW_SIZE, SQUARE_SIZE },
                       RendererColor{ 1, 1, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    int32_t middle = WINDOW_SIZE / 2;
    const uint8_t* fade = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + middle) *
                                              RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && test_pixel_is(pixels.data(), 0, SQUARE_CENTER, red) &&
                        fade[0] > MIDDLE_LOW && fade[1] < FRINGE_LIMIT && fade[2] < FRINGE_LIMIT,
               "a SMOOTH shader texture reads back as straight alpha without a fringe");

    // A render target as a shader texture (a light map, say): drawn green, then shown.
    RendererTextureHandle light = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                TARGET_SIZE);
    RendererTextureHandle light_second[] = { RendererTextureHandle{}, light };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, light);
    renderer_clear(renderer, RendererColor{ 0, 1, 0 });
    renderer_set_render_target(renderer, RendererTextureHandle{});
    renderer_set_shader(renderer, show_shader);
    renderer_set_shader_textures(renderer, light_second, 2);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 1, 1 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, green),
               "a render target works as a shader texture");

    // The same textures again don't split the batch; different ones do.
    RendererRect tiny = { 0, 0, 1, 1 };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_shader(renderer, mask_shader);
    renderer_set_shader_textures(renderer, &mask, 1);
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_set_shader_textures(renderer, &mask, 1);
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_set_shader_textures(renderer, &edge, 1);
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 3 && stats.draw_calls == 2,
               "a shader texture change starts a new draw, the same textures don't");

    // A frame starts with no shader textures: the mask shader then cuts everything.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 1 });
    renderer_set_shader(renderer, mask_shader);
    renderer_draw_rect(renderer, test_square(0, 0), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, blue),
               "a frame starts with no shader textures");

    // Destroying a shader texture in use draws what was recorded with it first.
    RendererTextureHandle doomed = renderer_create_texture(renderer, mask_description);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 1 });
    renderer_set_shader(renderer, mask_shader);
    renderer_set_shader_textures(renderer, &doomed, 1);
    renderer_draw_rect(renderer, two_squares, RendererColor{ 1, 0, 0 });
    renderer_destroy_texture(renderer, doomed);
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 1, 0, 0 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 0, 1, blue),
               "destroying a shader texture in use draws earlier quads with it first");

    // The render target being drawn into can't also be read; it is left out with a warning.
    log_info("The next warning is expected: the test reads the target it draws into");
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_render_target(renderer, light);
    renderer_set_shader(renderer, show_shader);
    renderer_set_shader_textures(renderer, light_second, 2);
    renderer_draw_rect(renderer, tiny, RendererColor{ 1, 1, 1 });
    renderer_end_frame(renderer);
    test_check(run, !renderer_is_device_lost(*renderer),
               "reading the target being drawn into is skipped safely");

    renderer_destroy_texture(renderer, light);
    renderer_destroy_texture(renderer, edge);
    renderer_destroy_texture(renderer, mask);
    renderer_destroy_shader(renderer, show_shader);
    renderer_destroy_shader(renderer, mask_shader);
}

static void test_meshes(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    uint32_t quad_index_count = sizeof(QUAD_INDICES) / sizeof(QUAD_INDICES[0]);

    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);

    // A textured quad two squares wide: red half, green half.
    float wide = 2 * SQUARE_SIZE;
    RendererVertex textured[] = {
        { 0, 0, 0, 0 },
        { wide, 0, 1, 0 },
        { wide, SQUARE_SIZE, 1, 1 },
        { 0, SQUARE_SIZE, 0, 1 },
    };

    // An untextured quad on the second row, red on the left fading to blue on the right.
    RendererColor left = { 1, 0, 0 };
    RendererColor right = { 0, 0, 1 };
    float row = SQUARE_SIZE;
    float full = (float)WINDOW_SIZE;
    RendererVertex fading[] = {
        { 0, row, 0, 0, left },
        { full, row, 0, 0, right },
        { full, row + SQUARE_SIZE, 0, 0, right },
        { 0, row + SQUARE_SIZE, 0, 0, left },
    };

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_mesh(renderer, across, textured, 4, QUAD_INDICES, quad_index_count);
    renderer_draw_mesh(renderer, RendererTextureHandle{}, fading, 4, QUAD_INDICES,
                       quad_index_count);
    renderer_draw_rect(renderer, test_square(3, 3), RendererColor{ 0, 1, 0 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);

    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green) &&
                        test_square_is(pixels.data(), 2, 0, black),
               "a textured mesh draws its texture where its vertices say");

    int32_t middle = WINDOW_SIZE / 2;
    int32_t fading_row = (int32_t)row + SQUARE_CENTER;
    const uint8_t* mixed = pixels.data() + (fading_row * WINDOW_SIZE + middle) *
                                               RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && mixed[0] > MIDDLE_LOW && mixed[0] < MIDDLE_HIGH &&
                        mixed[2] > MIDDLE_LOW && mixed[2] < MIDDLE_HIGH && mixed[1] == 0,
               "vertex colors blend across an untextured mesh");
    test_check(run, stats.draw_calls == 1, "meshes batch with other quads");

    // A bad index skips its triangle only: the top-right half of the quad stays.
    log_info("The next warning is expected: the test gives a mesh a bad index");
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_mesh(renderer, across, textured, 4, BAD_INDICES, quad_index_count);
    renderer_end_frame(renderer);
    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 1, "a triangle with a bad index is skipped, the rest drawn");

    // The camera applies to meshes like everything else.
    RendererVertex spot[] = {
        { CAMERA_SPOT, CAMERA_SPOT, 0, 0, left },
        { CAMERA_SPOT + SQUARE_SIZE, CAMERA_SPOT, 0, 0, left },
        { CAMERA_SPOT + SQUARE_SIZE, CAMERA_SPOT + SQUARE_SIZE, 0, 0, left },
        { CAMERA_SPOT, CAMERA_SPOT + SQUARE_SIZE, 0, 0, left },
    };
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_set_camera(renderer, RendererCamera{ CAMERA_SPOT, CAMERA_SPOT, 1.0f });
    renderer_draw_mesh(renderer, RendererTextureHandle{}, spot, 4, QUAD_INDICES,
                       quad_index_count);
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, captured && test_square_is(pixels.data(), 2, 2, red),
               "the camera applies to meshes");

    // An invalid texture draws nothing.
    RendererTextureHandle stale = across;
    renderer_destroy_texture(renderer, across);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_mesh(renderer, stale, textured, 4, QUAD_INDICES, quad_index_count);
    renderer_end_frame(renderer);
    stats = renderer_get_frame_stats(*renderer);
    test_check(run, stats.quads == 0, "a mesh with an invalid texture draws nothing");
}

// Draws a white square turned an eighth of a turn on black and counts pixels that are neither
// black nor white: the partly covered edge pixels anti-aliasing makes.
static uint32_t test_count_partial_pixels(RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererTextureDescription white_description = { 1, 1, &WHITE_OPAQUE_PIXEL };
    RendererTextureHandle white = renderer_create_texture(renderer, white_description);

    RendererSprite turned = {};
    turned.texture = white;
    turned.rect = RendererRect{ 16, 16, 32, 32 };
    turned.rotation = EIGHTH_TURN;

    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_sprite(renderer, turned);
    int32_t width = 0;
    int32_t height = 0;
    bool captured = renderer_capture_frame(renderer, pixels.data(), pixels.size(),
                                           &width, &height);
    renderer_end_frame(renderer);
    renderer_destroy_texture(renderer, white);

    // A frame with no fully white pixel drew nothing: that must not pass as "no partial pixels".
    uint32_t partial = 0;
    uint32_t full = 0;
    for (int32_t index = 0; captured && index < width * height; ++index)
    {
        uint8_t value = pixels[index * RGBA_BYTES_PER_PIXEL];
        partial += (value != 0 && value != CHANNEL_MAX) ? 1 : 0;
        full += value == CHANNEL_MAX ? 1 : 0;
    }

    return full > 0 ? partial : TEST_NOTHING_DRAWN;
}

static bool test_restart_renderer(RendererState* renderer,
                                  const PlatformState& platform,
                                  uint32_t multisample_count)
{
    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.multisample_count = multisample_count;
    return renderer_init(renderer, description);
}

static void test_anti_aliasing(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform)
{
    bool started = test_restart_renderer(renderer, platform, 1);
    uint32_t partial_without = started ? test_count_partial_pixels(renderer) : 0;
    test_check(run, started && partial_without == 0,
               "without anti-aliasing, a turned square's edge pixels are all or nothing");

    started = test_restart_renderer(renderer, platform, ANTI_ALIASING_SAMPLES);
    uint32_t partial_with = started ? test_count_partial_pixels(renderer) : 0;
    test_check(run, started && partial_with >= MIN_PARTIAL_PIXELS,
               "with anti-aliasing, a turned square's edges are smoothed");

    // The anti-aliased image follows the window when there is no fixed game size.
    bool resized = started && renderer_resize(renderer, RESIZED_WINDOW, RESIZED_WINDOW);
    int32_t game_width = 0;
    int32_t game_height = 0;
    if (resized)
    {
        renderer_get_game_size(*renderer, &game_width, &game_height);
    }
    test_check(run, resized && game_width == RESIZED_WINDOW && game_height == RESIZED_WINDOW &&
                        test_count_partial_pixels(renderer) >= MIN_PARTIAL_PIXELS,
               "an anti-aliased game image follows a window resize");

    log_info("The next warning is expected: the test asks for more anti-aliasing than exists");
    started = test_restart_renderer(renderer, platform, IMPOSSIBLE_SAMPLES);
    test_check(run, started && test_count_partial_pixels(renderer) == 0,
               "an impossible anti-aliasing count falls back to none");
}

static void test_shapes(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor black = { 0, 0, 0 };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererColor red_color = { 1, 0, 0 };
    RendererColor green_color = { 0, 1, 0 };
    float thickness = 2.0f;

    // Top half: a horizontal line along y = 4, a diagonal across the first square, and an
    // outlined square. Bottom half: a filled circle and a ring.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    shapes_draw_line(renderer, RendererPoint{ 16, 4 }, RendererPoint{ 48, 4 }, thickness,
                     red_color);
    shapes_draw_line(renderer, RendererPoint{ 0, 0 }, RendererPoint{ 16, 16 }, thickness,
                     green_color);
    shapes_draw_rect_outline(renderer, RendererRect{ 48, 0, 16, 16 }, thickness, red_color);
    shapes_draw_circle(renderer, RendererPoint{ 16, 48 }, 10, green_color);
    shapes_draw_circle_outline(renderer, RendererPoint{ 48, 48 }, 12, thickness, red_color);
    shapes_draw_line(renderer, RendererPoint{ 5, 5 }, RendererPoint{ 5, 5 }, thickness, red_color);
    shapes_draw_circle(renderer, RendererPoint{ 5, 5 }, 0, red_color);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());
    RendererFrameStats stats = renderer_get_frame_stats(*renderer);

    test_check(run, captured && test_pixel_is(pixels.data(), 30, 4, red) &&
                        test_pixel_is(pixels.data(), 30, 1, black) &&
                        test_pixel_is(pixels.data(), 30, 7, black),
               "a line covers its thickness and no more");
    test_check(run, captured && test_pixel_is(pixels.data(), 8, 8, green) &&
                        test_pixel_is(pixels.data(), 12, 3, black),
               "a diagonal line runs corner to corner");
    test_check(run, captured && test_pixel_is(pixels.data(), 48, 8, red) &&
                        test_pixel_is(pixels.data(), 63, 8, red) &&
                        test_pixel_is(pixels.data(), 56, 0, red) &&
                        test_pixel_is(pixels.data(), 56, 15, red) &&
                        test_pixel_is(pixels.data(), 56, 8, black),
               "a rect outline draws the border and leaves the inside");
    test_check(run, captured && test_pixel_is(pixels.data(), 16, 48, green) &&
                        test_pixel_is(pixels.data(), 16, 40, green) &&
                        test_pixel_is(pixels.data(), 4, 36, black),
               "a filled circle covers its inside and not the corners");
    test_check(run, captured && test_pixel_is(pixels.data(), 48, 37, red) &&
                        test_pixel_is(pixels.data(), 48, 48, black) &&
                        test_pixel_is(pixels.data(), 48, 32, black),
               "a ring draws its band and leaves the middle and outside");
    test_check(run, stats.draw_calls == 1, "shapes batch with each other");
}

static void test_texture_updates(TestRun* run, RendererState* renderer)
{
    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    TestColor blue = { 0, 0, CHANNEL_MAX };
    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererRect first_row = { 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE };
    RendererRect second_row = { 0, SQUARE_SIZE, 2 * SQUARE_SIZE, SQUARE_SIZE };

    RendererTextureDescription description = { 2, 1, RED_GREEN_PIXELS };
    description.updatable = true;
    RendererTextureHandle canvas = renderer_create_texture(renderer, description);
    test_check(run, canvas.value != 0, "an updatable texture can be created");

    // Drawn, then its left texel turned blue, then drawn again in the same frame: the first draw
    // keeps the old pixels, the second shows the new one, the right texel is untouched.
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, canvas, first_row);
    bool updated = renderer_update_texture(renderer, canvas, 0, 0, 1, 1, BLUE_PIXELS);
    renderer_draw_texture(renderer, canvas, second_row);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    test_check(run, updated, "an updatable texture can be updated");
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green),
               "quads drawn before an update keep the old pixels");
    test_check(run, captured && test_square_is(pixels.data(), 0, 1, blue) &&
                        test_square_is(pixels.data(), 1, 1, green),
               "quads drawn after an update show the new pixels, only in the region");

    // The whole texture at once; then the change lasts into later frames.
    updated = renderer_update_texture(renderer, canvas, 0, 0, 2, 1, BLUE_PIXELS);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, canvas, first_row);
    captured = test_capture(renderer, pixels.data(), pixels.size());
    test_check(run, updated && captured && test_square_is(pixels.data(), 0, 0, blue) &&
                        test_square_is(pixels.data(), 1, 0, blue),
               "a whole-texture update lasts into later frames");

    // A SMOOTH updatable texture: the new pixels show (premultiplied, with mipmaps remade).
    RendererTextureDescription smooth_description = { 2, 1, RED_GREEN_PIXELS };
    smooth_description.filter = RendererTextureFilter::SMOOTH;
    smooth_description.updatable = true;
    RendererTextureHandle smooth = renderer_create_texture(renderer, smooth_description);
    updated = renderer_update_texture(renderer, smooth, 0, 0, 2, 1, BLUE_PIXELS);
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, smooth, first_row);
    renderer_draw_texture(renderer, smooth, RendererRect{ 0, 2 * SQUARE_SIZE, 2, 2 });
    captured = test_capture(renderer, pixels.data(), pixels.size());
    const uint8_t* tiny = pixels.data() + (2 * (int32_t)SQUARE_SIZE * WINDOW_SIZE) *
                                               RGBA_BYTES_PER_PIXEL;
    test_check(run, updated && captured && test_square_is(pixels.data(), 0, 0, blue) &&
                        tiny[2] == CHANNEL_MAX && tiny[0] == 0,
               "a SMOOTH texture's update shows, mipmaps included");

    // Refusals: a texture that isn't updatable, a region outside the texture.
    log_info("The next errors are expected: the test makes updates that must be refused");
    RendererTextureDescription fixed_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle fixed = renderer_create_texture(renderer, fixed_description);
    test_check(run, !renderer_update_texture(renderer, fixed, 0, 0, 1, 1, BLUE_PIXELS),
               "a texture that isn't updatable refuses updates");
    test_check(run, !renderer_update_texture(renderer, canvas, 1, 0, 2, 1, BLUE_PIXELS) &&
                        !renderer_update_texture(renderer, canvas, -1, 0, 1, 1, BLUE_PIXELS),
               "an update outside the texture is refused");

    renderer_destroy_texture(renderer, fixed);
    renderer_destroy_texture(renderer, smooth);
    renderer_destroy_texture(renderer, canvas);
}

static bool test_channel_near(uint8_t value, uint8_t wanted)
{
    int32_t difference = (int32_t)value - (int32_t)wanted;
    return difference >= -ROUNDING && difference <= ROUNDING;
}

static void test_gamma_correct(TestRun* run,
                               RendererState* renderer,
                               const PlatformState& platform)
{
    renderer_shutdown(renderer);

    RendererDescription description = {};
    description.native_window = platform.window_handle;
    description.width = WINDOW_SIZE;
    description.height = WINDOW_SIZE;
    description.gamma_correct = true;
    description.multisample_count = ANTI_ALIASING_SAMPLES;

    bool started = renderer_init(renderer, description);
    test_check(run, started, "the renderer starts with gamma correction and anti-aliasing");
    if (!started)
    {
        return;
    }

    std::array<uint8_t, FRAME_BYTES> pixels = {};
    RendererTextureDescription across_description = { 2, 1, RED_GREEN_PIXELS };
    RendererTextureHandle across = renderer_create_texture(renderer, across_description);
    RendererTextureDescription ramp_description = { 2, 1, WHITE_BLACK_ACROSS };
    ramp_description.filter = RendererTextureFilter::SMOOTH;
    RendererTextureHandle ramp = renderer_create_texture(renderer, ramp_description);
    RendererTextureHandle target = renderer_create_render_target(renderer, TARGET_SIZE,
                                                                 TARGET_SIZE);

    // Into a render target: an opaque mid grey, read back through it later.
    renderer_begin_frame(renderer, RendererColor{ 0.5f, 0.5f, 0.5f });
    renderer_set_render_target(renderer, target);
    renderer_clear(renderer, RendererColor{ 0.5f, 0.5f, 0.5f });
    renderer_set_render_target(renderer, RendererTextureHandle{});

    // Row 0: the red/green texture (opaque) and half-transparent white over black.
    // Row 1: an opaque grey vertex color, the grey render target.
    // Row 2: the SMOOTH white-to-black ramp across the whole width.
    // Row 3: the clear color shows.
    renderer_draw_texture(renderer, across, RendererRect{ 0, 0, 2 * SQUARE_SIZE, SQUARE_SIZE });
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 0, 0, 0 });
    renderer_draw_rect(renderer, test_square(2, 0), RendererColor{ 1, 1, 1, 0.5f });
    renderer_draw_rect(renderer, test_square(0, 1), RendererColor{ 0.5f, 0.5f, 0.5f });
    renderer_draw_texture(renderer, target, test_square(1, 1));
    RendererRect ramp_row = { 0, 2 * SQUARE_SIZE, (float)WINDOW_SIZE, SQUARE_SIZE };
    renderer_draw_texture(renderer, ramp, ramp_row);
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    int32_t size = (int32_t)SQUARE_SIZE;
    const uint8_t* half_white = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + 2 * size +
                                                 SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* grey = pixels.data() + ((size + SQUARE_CENTER) * WINDOW_SIZE + SQUARE_CENTER) *
                                              RGBA_BYTES_PER_PIXEL;
    const uint8_t* target_grey = pixels.data() + ((size + SQUARE_CENTER) * WINDOW_SIZE + size +
                                                  SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* ramp_middle = pixels.data() + ((2 * size + SQUARE_CENTER) * WINDOW_SIZE +
                                                  WINDOW_SIZE / 2 - 1) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* clear = pixels.data() + ((3 * size + SQUARE_CENTER) * WINDOW_SIZE +
                                            SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;

    TestColor red = { CHANNEL_MAX, 0, 0 };
    TestColor green = { 0, CHANNEL_MAX, 0 };
    test_check(run, captured && test_square_is(pixels.data(), 0, 0, red) &&
                        test_square_is(pixels.data(), 1, 0, green),
               "with gamma correction, opaque texture colors are unchanged");
    test_check(run, captured && test_channel_near(grey[0], SRGB_HALF) &&
                        test_channel_near(clear[0], SRGB_HALF) &&
                        test_channel_near(target_grey[0], SRGB_HALF),
               "with gamma correction, vertex, clear and render target colors are unchanged");
    test_check(run, captured && half_white[0] >= LINEAR_HALF_LOW &&
                        half_white[0] <= LINEAR_HALF_HIGH,
               "with gamma correction, half-transparent white is half the light, not 128");
    test_check(run, captured && ramp_middle[0] >= LINEAR_HALF_LOW - 8 &&
                        ramp_middle[0] <= LINEAR_HALF_HIGH,
               "with gamma correction, SMOOTH filtering blends light, not sRGB numbers");

    renderer_destroy_texture(renderer, target);
    renderer_destroy_texture(renderer, ramp);
    renderer_destroy_texture(renderer, across);
}

// Writes the low count bits of value into block from bit onward, lowest bit first (BC7's order).
static void test_write_bits(uint8_t* block, uint32_t* bit, uint32_t value, uint32_t count)
{
    for (uint32_t index = 0; index < count; ++index)
    {
        if ((value >> index) & 1u)
        {
            block[*bit / 8] |= (uint8_t)(1u << (*bit % 8));
        }
        *bit += 1;
    }
}

// A solid opaque BC7 block in mode 6: two equal endpoints of 7-bit channels plus a shared low bit
// (1 here, so 0 comes out as 1 of 255), and all indices 0 (the bits left at 0).
static void test_bc7_solid_block(uint8_t* block, uint32_t red, uint32_t green, uint32_t blue)
{
    uint32_t bit = 0;
    test_write_bits(block, &bit, BC7_MODE_6, BC7_MODE_6_BITS);
    uint32_t channels[] = { red, green, blue, BC7_CHANNEL_MAX };
    for (uint32_t channel : channels)
    {
        test_write_bits(block, &bit, channel, BC7_CHANNEL_BITS);
        test_write_bits(block, &bit, channel, BC7_CHANNEL_BITS);
    }
    test_write_bits(block, &bit, 1, 1);
    test_write_bits(block, &bit, 1, 1);
}

static void test_compressed_textures(TestRun* run, RendererState* renderer)
{
    std::array<uint8_t, FRAME_BYTES> pixels = {};

    RendererTextureDescription bc1_description = { BLOCK_PIXELS, BLOCK_PIXELS, BC1_RED_BLOCK };
    bc1_description.format = RendererTextureFormat::BC1;
    bc1_description.pixels_size = sizeof(BC1_RED_BLOCK);
    RendererTextureHandle bc1 = renderer_create_texture(renderer, bc1_description);

    // Two BC7 levels: red at 4x4, green at 2x2 (still one block).
    uint8_t bc7_levels[2 * BC7_BLOCK_BYTES] = {};
    test_bc7_solid_block(bc7_levels, BC7_CHANNEL_MAX, 0, 0);
    test_bc7_solid_block(bc7_levels + BC7_BLOCK_BYTES, 0, BC7_CHANNEL_MAX, 0);
    RendererTextureDescription bc7_description = { BLOCK_PIXELS, BLOCK_PIXELS, bc7_levels };
    bc7_description.format = RendererTextureFormat::BC7;
    bc7_description.filter = RendererTextureFilter::SMOOTH;
    bc7_description.mip_levels = 2;
    bc7_description.pixels_size = sizeof(bc7_levels);
    RendererTextureHandle bc7 = renderer_create_texture(renderer, bc7_description);
    test_check(run, bc1.value != 0 && bc7.value != 0, "BC1 and BC7 textures create");

    // BC1 and BC7 drawn a square big (top level); BC7 drawn 2x2 pixels (its second level).
    renderer_begin_frame(renderer, RendererColor{ 0, 0, 0 });
    renderer_draw_texture(renderer, bc1, test_square(0, 0));
    renderer_draw_texture(renderer, bc7, test_square(1, 0));
    renderer_draw_texture(renderer, bc7, RendererRect{ 0, 2 * SQUARE_SIZE, 2, 2 });
    bool captured = test_capture(renderer, pixels.data(), pixels.size());

    const uint8_t* bc7_big = pixels.data() + (SQUARE_CENTER * WINDOW_SIZE + (int32_t)SQUARE_SIZE +
                                              SQUARE_CENTER) * RGBA_BYTES_PER_PIXEL;
    const uint8_t* bc7_small = pixels.data() + (2 * (int32_t)SQUARE_SIZE * WINDOW_SIZE) *
                                                   RGBA_BYTES_PER_PIXEL;
    test_check(run, captured && test_square_is(pixels.data(), 0, 0,
                                              TestColor{ CHANNEL_MAX, 0, 0 }),
               "a BC1 block decodes to its color");
    test_check(run, captured && bc7_big[0] == CHANNEL_MAX && bc7_big[1] <= NEARLY_ZERO &&
                        bc7_big[2] <= NEARLY_ZERO,
               "a BC7 block decodes to its color");
    test_check(run, captured && bc7_small[1] >= CHANNEL_MAX - NEARLY_ZERO &&
                        bc7_small[0] <= NEARLY_ZERO,
               "a compressed texture's own mip levels are used when it is drawn small");

    // Refusals: a size that isn't whole blocks, updatable, mip levels on RGBA8.
    log_info("The next errors are expected: the test makes compressed textures that are refused");
    RendererTextureDescription odd = bc1_description;
    odd.width = BLOCK_PIXELS + 2;
    RendererTextureDescription changing = bc1_description;
    changing.updatable = true;
    RendererTextureDescription plain_levels = { 2, 1, RED_GREEN_PIXELS };
    plain_levels.mip_levels = 2;
    test_check(run, renderer_create_texture(renderer, odd).value == 0 &&
                        renderer_create_texture(renderer, changing).value == 0 &&
                        renderer_create_texture(renderer, plain_levels).value == 0,
               "bad compressed textures are refused");

    // The data must be exactly what the size, format and levels need: a BC1 block called BC7
    // (half the bytes), more levels than given, or no size at all.
    RendererTextureDescription mislabeled = bc1_description;
    mislabeled.format = RendererTextureFormat::BC7;
    RendererTextureDescription too_many_levels = bc7_description;
    too_many_levels.mip_levels = 3;
    RendererTextureDescription no_size = bc1_description;
    no_size.pixels_size = 0;
    test_check(run, renderer_create_texture(renderer, mislabeled).value == 0 &&
                        renderer_create_texture(renderer, too_many_levels).value == 0 &&
                        renderer_create_texture(renderer, no_size).value == 0,
               "compressed data of the wrong size is refused instead of read past");

    renderer_destroy_texture(renderer, bc7);
    renderer_destroy_texture(renderer, bc1);
}
