# pizzabox AI Guide

This file stores standing instructions and project memory that should guide future AI assistance on pizzabox.

## Project Memory
- Call this project `pizzabox`.
- Use the `notes` folder to store Markdown files.
- The engine uses C++20, but code should be written in a C-style subset.
- Prefer structs plus free functions, explicit state passing, and arena-based allocation.
- Use Linux-style naming: kebab-case folders and snake_case files.
- Keep platform-specific code behind `platform.h` and renderer-specific code behind `renderer.h`; future builds should swap implementations without changing game code.
- Use the arena allocator for project-owned memory and tag allocations with stable strings.
- Use CMake for builds.
- Keep audio backend details behind `audio.h`; the current implementation uses XAudio2 until miniaudio is added.

## Documentation Habits
- Keep durable project notes in Markdown files under `notes`.
- Update this guide when the user gives a recurring instruction that should be remembered for future work.
- Keep implementation plans and architecture notes aligned with the `pizzabox` project name.
