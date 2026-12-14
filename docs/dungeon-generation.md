# Dungeon, item, trap and monster generation

All generation below is driven by the single gameplay RNG described in
[`randomness.md`](randomness.md). The function names are generated C names; addresses are 68k
addresses from the original application.

## Per-level pipeline

`main` (`f_02C008`, `seg_15.c`) runs this sequence for each generated level:

1. `f_02AA62` — clear/reset level data and lists.
2. `f_02A304` — generate the dungeon map (rooms, passages, special level handling).
3. `f_02F604` — generate and place objects/items; also places room gold via `f_02F69E`.
4. `f_03002C` — choose a random valid floor cell and mark stairs.
5. `f_036E36` — generate traps.
6. `f_02D320` — create and place monsters.
7. `f_02B926`, `f_02C8F2`, `f_031204` — status/welcome, drawing and the play loop.

## Map layout (`f_02A304`)

- Map grid: `0xEF62D4`, 24 rows × 80 columns of 16-bit cell flags. Each row has stride `0xA4`
  bytes (82 words, so 160 bytes of cells plus padding).
- Room records: `0xEF753E`, 9 rooms × 48 (`0x30`) bytes. Each holds room bounds, flags and four
  10-byte door/connection slots.
- Room ordering array: `0xEF3568`, 9 bytes.

### Level setup

- `f_0329A2` frees/clears resources from the previous map.
- Dungeon level is `0xEF340E`, incremented up to 99; `0xEF3410` tracks the maximum level seen.
- `f_02A5AE` builds each room inside one of nine macro-grid regions:

  | Room row | X range | Y range |
  | --- | --- | --- |
  | top | `0..25`, `27..51`, `53..79` | `1..6` |
  | middle | same three columns | `8..14` |
  | bottom | same three columns | `16..22` |

- First `random(0, 5)` selects one of six lines on the 3×3 grid:
  - rows `(0,1,2)`, `(3,4,5)`, `(6,7,8)`
  - columns `(0,3,6)`, `(1,4,7)`, `(2,5,8)`
- The three rooms on the chosen line are always generated. Each of the other six rooms is
  generated with a 40% chance (`f_03196C(40)`).
- Room dimensions:
  - height `random(4, 6)`
  - width `random(7, 23)`
  - position randomised within the room's macro-grid band
- Interior/border cells are written with room floor/wall bits.

### Passages and special rooms

- `f_02BD2A` shuffles the room order with 27 random swaps of two indices `0..8`.
- `f_02A7F0` attempts to connect neighbouring rooms in shuffled order:
  - `f_02AB28` picks/extends a passage from a room edge;
  - `f_02AC94` carves an L-shaped corridor between endpoints;
  - successful connections are stored in the room's four connection slots.
- `f_02AE9A` adds extra room/passage connections driven by level-dependent percentage rolls
  (`5 * level / 4`, plus `level` above level 15).
- `f_028540` also chooses a random special/maze-level number `1..10` stored at `0xEF73DA`.
  When the current level matches, `f_02A304` has a 1% roll to take the alternate maze layout
  path (`f_02A5AE` called with its maze mode argument).

### Stairs and amulet

- `f_03002C` calls `f_032600` to find a random cell with only valid room/corridor bits and sets
  the stairs bit (`0x4`) there.
- At the end of map generation, `f_0310C0` scans the level object list for an object with type
  bit `0x100` (Amulet of Yendor). If the level is at least 26 and it is absent, `f_03025A`
  creates one.

## Items (`f_02F604`, `f_02FA7E`)

### Object count

- `f_02F604` returns early when `dun_level < 0xEF3410` (highest level reached).
- Otherwise the count is:
  - 50/50 coin flip (`f_031988`): `random(2, 4)` or `random(3, 5)`
  - then increments while `f_03196C(33)` is true (geometric extra items).
- Each object is created by `f_02FA7E`, placed by `f_030276` using `f_02F81C` and `f_032600`
  to find a free cell.

### Object category

`f_02FB50` rolls `random(1, 91)`:

| Roll | Category | Probability | Constructor |
| --- | --- | --- | --- |
| 1–30 | scroll | 30/91 | `f_02FBA8` |
| 31–60 | potion | 30/91 | `f_02FC72` |
| 61–64 | stick/wand/staff | 4/91 | `f_02FF7C` |
| 65–74 | weapon | 10/91 | `f_02FD5E` |
| 75–83 | armor | 9/91 | `f_02FEF2` |
| 84–88 | food | 5/91 | `f_02FFF0` |
| 89–91 | ring | 3/91 | `f_031D54` |

There is also a depth-based override in `f_02FA7E`: when `dun_level / 2` exceeds the global
counter `EF4156`, it forces a food object and increments `EF4156`.

Constructors roll subtype tables and per-object values. For example:

- weapons (`f_02FD5E`) choose damage strings `1d1` … `4d5`;
- armor (`f_02FEF2`) rolls base AC/enchantment-related fields;
- rings (`f_031D54`) select from the ring effect list;
- object type values used by naming code (`f_02F8EC`): `1` armor, `2` weapon, `4` scroll,
  `8` potion, `0x20` food, `0x40` stick/wand, `0x80` ring, `0x100` amulet.

### Room gold (`f_02F69E`)

For each room whose flag bits indicate treasure/gold eligibility:

- if the room has the lower flag, a 46% roll (`f_03196C(0x2e)`) decides whether to place gold;
- the other flag places gold without that roll;
- up to 50 random points are tried until a floor/door cell is found;
- `f_02F794` creates the gold object:
  - type `0x10`
  - amount `random(level * 2, level * 16)`, plus half that amount again for the special room
    flag.

## Traps (`f_036E36`)

Trap count by dungeon level:

| Dungeon level | Count |
| --- | --- |
| ≤ 2 | 0 |
| 3–7 | `random(0, 2)` |
| 8–11 | `random(1, 2)` |
| 12–16 | `random(2, 3)` |
| 17–21 | `random(2, 4)` |
| 22–28 | `random(3, 5)` |
| > 28 | `random(5, 10)` |

Each trap:

- type is `random(0..5)`: trap door, bear trap, teleport trap, poison dart trap, sleeping gas
  trap, rust trap;
- stored in the 10-entry array at `0xEFF818` as 6-byte `(type, x, y)` records;
- placed on a valid empty room cell, and the map cell is marked with the trap bits (`0x300`).

## Monsters (`f_02D320`, `f_02D39A`)

- `f_02D320` makes `random(4, 6)` placement attempts per level.
- Creating a monster (`f_02D39A`):
  1. Pick a uniformly random index `random(0..25)`.
  2. Refer to the 26 monster names at `0xEF36D4` (`aquator`, `bat`, `centaur`, … `zombie`) and
     the corresponding 94-byte templates at `0xEF373C`.
  3. Reject and reroll if the current dungeon level is outside the template's min/max level
     range at offsets `+0x32` and `+0x34`.
  4. Copy the template into a new monster instance, roll random per-instance fields, and place
     it at a random valid empty cell (`f_02E2B2`, after locating one with `f_032600`).

Monster type selection is therefore rejection sampling from the 26-entry table by level range,
not weighted sampling. Later wandering/extra monster spawns reuse the same table and RNG.
