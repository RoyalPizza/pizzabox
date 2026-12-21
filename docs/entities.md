# pizzabox entities

**Status: draft, not agreed.** Nothing here is built yet. Items marked **Open** are waiting on the
user. Assumes a generic 2D engine (not decided yet, but the user is leaning that way).

## Goal

A simple way for any 2D game to keep its things (player, enemies, bullets, doors, pickups) that
fits the C++ standard: plain structs, free functions, `switch` dispatch, memory from arenas.

## Shape

- **One struct for every entity.** One `Entity` struct holds every field any entity might use, with
  flags saying which parts are on. No ECS, no components, no inheritance. An entity's `kind` picks
  its behaviour through a `switch` in game code.
- **A fixed pool in the level arena.** Entities live in one array, made when a level loads and
  freed with the level. Freed slots go on a free list and are reused.
- **Handles, not pointers.** Code keeps an `EntityHandle` (slot index + generation). Reusing a slot
  bumps its generation, so an old handle gives `nullptr` instead of the wrong entity. Index 0 is
  never used, so a zeroed handle means "no entity".
- **Destroy at the end of the frame.** `entity_destroy` only marks the entity; slots are freed
  after the frame's updates, so loops over entities never see a slot change under them.

## Sketch (to show the idea, not final code)

```cpp
struct EntityHandle
{
    uint32_t index;        // 0 = no entity
    uint32_t generation;
};

struct Entity
{
    uint32_t generation;
    uint32_t flags;               // ENTITY_FLAG_ALIVE, _VISIBLE, _DESTROYED, ...
    uint16_t kind;                // the game's own kinds; the engine doesn't know them
    float x, y;                   // world pixels
    float previous_x, previous_y; // at the last fixed step, for drawing between steps
    float velocity_x, velocity_y;
    // sprite, draw layer, ... (see draw order below)
    // game fields: Open 1
};

struct EntityPool
{
    Entity* entities;
    uint32_t capacity;
    uint32_t high_water;          // loops stop here
    uint32_t free_head;
};

bool entity_pool_init(EntityPool* pool, Arena* arena, uint32_t capacity);
EntityHandle entity_create(EntityPool* pool, uint16_t kind);
Entity* entity_get(EntityPool* pool, EntityHandle handle);   // nullptr if gone
void entity_destroy(EntityPool* pool, EntityHandle handle);
void entity_pool_free_destroyed(EntityPool* pool);           // end of frame
```

## Fits with what exists

- `game_fixed_update` copies `x, y` to `previous_x, previous_y` before moving things; drawing blends
  the two the same way the current demo blends its triangle angle.
- Positions are world pixels, y down, like the renderer.
- Culling uses `renderer/camera.hpp`'s visible rect.

## Not in this system

Physics, collision and tilemaps: separate docs, after generic-or-tamer is decided. Loading starting
values from TOML: when the data system exists.

## Open

1. **How a game adds its own fields.** The engine can't know a game's fields (health, ammo, AI
   state). Options: the engine's `Entity` includes a struct the game defines in its own header; a
   fixed block of bytes the game casts; or the game owns the whole `Entity` struct and the engine
   only gives the pool and handles.
2. **Capacity.** A fixed maximum per level (set when the level loads), or a pool that can grow.
3. **Draw order.** A layer number per entity, plus optional sorting by y (for top-down games).
4. **Parent and child entities** (a gun attached to a player). In v1 or later.
