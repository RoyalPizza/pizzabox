# pizzabox Coding Standards

## Language
- Use C++20 files and toolchains.
- Write code in a C-style subset of C++.
- Prefer plain data, explicit ownership, and straightforward control flow.

## C-Style C++ Rules
- Use `struct` for data containers.
- Use free functions for behavior.
- Name functions with the system/type prefix pattern: `Renderer_Init`, `Arena_Alloc`, `Game_Update`.
- Pass state explicitly through pointers, usually as the first parameter: `System_DoThing(System* system, ...)`.
- Avoid classes, inheritance, virtual functions, exceptions, RTTI, templates for architecture, and hidden ownership.
- Avoid constructors/destructors for core engine behavior. Prefer explicit `Init` / `Shutdown` functions.

## Memory
- Use project arenas for allocations.
- Do not use `new`, `delete`, `malloc`, or `free` in engine code except inside allocator implementation or tightly isolated third-party integration.
- Make temporary allocation lifetime clear: frame, level, or permanent.
- Use `Arena_Alloc` or the typed arena allocation macros for project-owned memory.
- Tag arena allocations with a stable string so memory usage can be tracked by system.

## Data And Ownership
- Prefer fixed-size integer types where size matters: `uint32_t`, `int32_t`, `uint64_t`.
- Prefer simple handles over owning pointers for resources.
- Keep data layouts inspectable and debugger-friendly.
- Avoid implicit global state. If global state is unavoidable, isolate it in platform/bootstrap code.

## Files And Modules
- Keep systems separated by responsibility: platform, renderer, memory, resources, audio, gameplay, UI, tools.
- Use Linux-style naming for paths.
- Use kebab-case for folder names.
- Use snake_case for file names.
- Keep public platform behavior behind `platform.h`; implementation files such as `platform_win32.cpp` are selected by the build.
- Keep public renderer behavior behind `renderer.h`; implementation files such as `renderer_directx11.cpp` are selected by the build.
- Public headers should expose plain structs, enums, constants, and functions.
- Implementation files should own private helpers and backend-specific details.

## Build
- Build with CMake.
- Use `cmake -S . -B build` to configure.
- Use `cmake --build build` to compile.
- Output binaries to `bin/`.
- Keep CMake build intermediates in the ignored `build/` directory.
- Link third-party dependencies as static `.lib` files.

## Style
- Optimize for readable, explicit code over clever abstraction.
- Keep names descriptive and consistent.
- Keep comments focused on intent, invariants, or non-obvious behavior.
- Prefer ASCII in source and notes unless a file already requires otherwise.
