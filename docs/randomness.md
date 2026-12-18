# Random numbers and seeding

Mac Rogue 3.0 has its own random-number generator in recompiled game code. It does **not** call
the classic Mac Toolbox `Random` trap, even though the runtime implements that trap.

All gameplay randomness (rooms, passages, stair placement, items, traps and monsters) comes from
one deterministic stream owned by the game.

## Gameplay RNG

The implementation is in CODE segment 24 (`build/gen/seg_24.c`, generated from the original
resource fork).

| 68k address | Generated function | Role |
| --- | --- | --- |
| `0x031804` | `f_031804` | Seed/initialise the generator from one 16-bit word |
| `0x031894` | `f_031894` | Return the next raw random value |
| `0x03192C` | `f_03192C` | Uniform integer in an inclusive range `[lo, hi]` |
| `0x03196C` | `f_03196C` | Percentage roll: `random(1, 100) <= pct` |
| `0x031988` | `f_031988` | 50/50 coin flip (`next & 1`) |

### State

The state lives in the game's A5 globals, initialised from the application's `DATA`, `ZERO`
and `DREL` resources (the `ZERO` resource supplies run lengths for zero-filled stretches of
`DATA`):

- `0xEF7446`–`0xEF74C1`: 31 × 32-bit generator states
- `0xEF74C2`: first pointer into the state array (initially index 3)
- `0xEF74C6`: second pointer into the state array (initially index 0)
- `0xEF74CA`: state-array base pointer (`0xEF7446`)
- `0xEF74CE`: non-zero mode flag (enables the combined generator path)
- `0xEF74D0`: number of states (`31`)
- `0xEF74D2`: initial first-pointer index (`3`)
- `0xEF74D4`: end pointer (`base + 31 * 4 = 0xEF74C2`)

### Seeding (`f_031804`)

The function receives a 16-bit word and:

1. Stores it at `state[0]`.
2. Fills `state[1..30]` with the full 32-bit LCG
   `state[i] = state[i-1] * 1103515245 + 12345` (bit 31 is cleared on the output path in
   `f_031894`, not during seeding).
3. Sets `ptr1 = base + initial_index * 4` and `ptr2 = base`.
4. Calls `f_031894` `10 * 31 = 310` times to warm up the combined generator.

### Next value (`f_031894`)

In the configured combined mode:

```c
state[*ptr1] += state[*ptr2];
result = (state[*ptr1] >> 1) & 0x7fffffff;
advance ptr1 and ptr2 by one 32-bit entry, wrapping at the end pointer;
return result;
```

`f_03192C` takes the low 15 bits of a raw value (`& 0x7fff`), computes
`value % (hi - lo + 1) + lo`, and returns a 16-bit result. One 16-bit seed therefore determines
the entire gameplay RNG stream.

### Where the seed comes from

The main startup path (`main` is `f_02C008`) reaches `f_0285A0` — title/new-game setup — which
does:

```text
f_02BF4C  -> Toolbox TickCount trap (0xA975), return its low 16 bits
f_031804  -> seed the gameplay RNG with that word
```

Important consequences:

- The seed is taken **once**, during title/setup, before the player changes options or types a
  character name.
- Waiting on the title screen does not change the seed.
- There is no per-level or per-new-game reseeding in the original game loop.
- The same seed plus the same player actions reproduces the same levels, monsters, items and
  traps.

## The seeding bug in the Windows runtime

On a real classic Mac, `TickCount` counted 60 Hz ticks since system boot. Its low 16 bits had
1/60 s resolution and wrapped every ~18.2 minutes.

In the Win32 runtime (`centris/runtime/plat_host_win32.inc`), `plat_ticks()` was computed from `now_ms()` where
`now_ms()` was only time elapsed since `plat_init()` captured QueryPerformanceCounter `t0`.
`TickCount` therefore started at 0 on every launch. At the moment `f_02BF4C` read it, the value
was only the few ticks spent booting the game — typically a tiny number such as `0x02` headless
or `0x16` windowed under a debugger. Separate launches frequently landed on the same tick, got
the same seed, and generated identical content.

### Fix applied

`plat_init()` now records the host's boot-relative millisecond count in `boot_ms` and windowed
`now_ms()` includes it, so `TickCount` again behaves like a Mac `TickCount` (ticks since boot).
The game's original 16-bit seeding logic is preserved. Headless runs keep `boot_ms = 0` so
scripted virtual time remains repeatable for tests.

Regression test: `tests/unit_main.c`, `test_tickcount_tracks_system_uptime`, verifies the
`TickCount` trap in windowed mode tracks `GetTickCount64()` (system uptime), not process startup.

## Other generators in the binary

- `f_0240CE` (`seg_03.c`) is a separate 32-bit LCG
  `state = state * 1103515245 + 12345`, returning `state & 0x7fff`. Its state is at
  A5-relative `0xEFFF90`, initialised to `1` in `DATA`. It is called from `f_036088` (About /
  credits picture drawing) for small random jitter, is never reseeded, and does not affect
  gameplay.
- `centris/runtime/qd.c` implements Toolbox `Random` (`0xA861`) as a Park–Miller LCG using
  `LM_RndSeed`, initialised to `1` in `centris/runtime/core.c`. No generated game segment contains a
  call to `0xA861`.

## How the findings were verified

- Decompressed the application `DATA` resource using `ZERO` run lengths and applied `DREL`
  relocations to reconstruct the A5 global image.
- Traced the RNG callers in generated `build/gen/seg_*.c`; there are no `Random` trap calls in
  the game segments.
- Broke on `f_031804` under gdb: with a scripted new game the seed argument was `0x02`
  headless and `0x16` in a windowed run before the runtime fix.
