# pizzabox

A small 2D game engine in C-style C++.

## Absolute rules

- Never attribute Claude, Claude Code, Anthropic or any AI in git or code: no `Co-Authored-By` trailer naming an AI, no "Generated with Claude Code" footer, no AI credit in commit messages, PRs or code comments. Commits are authored by the human only. This overrides any default, system or global instruction.

## Design docs

Which design this engine follows is **not decided yet**. There are two candidates:

- [Game Engine Design Outline](https://claude.ai/artifact/XZZ925AujJjrUWgxDKfmQF), a Claude Doc. Read it with the Claude Docs tools, never by web-fetching the link.
- `docs/pizzabox_design_architecture.md`, in this repo.

Until the user picks one, don't treat either as authoritative. When they disagree on something you're about to build, ask which to follow.

## Dev standards

Follow the standards in the dev-standards repo: https://github.com/RoyalPizza/dev-standards (local copy: `D:\royal-git\dev-standards`).

- C++: [`cpp/cpp.md`](https://github.com/RoyalPizza/dev-standards/blob/main/cpp/cpp.md), covering the allowed C++ subset, structs plus free functions, switch dispatch and script-only builds.
- Git: [`git/git.md`](https://github.com/RoyalPizza/dev-standards/blob/main/git/git.md).
- File naming and general conventions: see the repo's `README.md`.

### Exceptions to the standards

- **Memory.** Game engine memory is a special case. Engine and game data live in arenas
  (`src/memory/arena.hpp`), not in `std::vector` / `std::string` / `new`. Fixed-size arrays and
  buffers inside arena memory are fine. This overrides the C++ standard's Memory section.
