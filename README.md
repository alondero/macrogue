# Mac Rogue for Windows (static recompilation)

`macrogue.exe` is Mac Rogue 3.0 (a 1990s 68000 Macintosh game written in Aztec C) translated
ahead of time into C and linked with a small reimplementation of the classic Mac OS Toolbox
on top of Win32. No emulator runs at play time: every 68k function in the original
application became a C function.

## Playing

    macrogue.exe [--scale N] [--data-dir DIR]

- Each of the game's windows is a Windows window. The map carries the menu bar (File, Commands,
  Objects, and Help for the About box), opened with the mouse or Alt as usual; Status, Messages and
  Moves float above it and minimise with it. Dialogs block the other windows until answered.
- Pop-up menus in dialogs, such as Sprite Size in Options, drop down below their control like a
  Windows list: click to open it and click an item, or press and drag to an item. Escape or a
  click elsewhere closes it without a change.
- The map's resize border and maximise button grow it across the desktop, showing more of the
  dungeon, up to the game's own limit of 2576x752 Mac pixels. Closing it asks before quitting.
- `--scale N` sets how many screen pixels draw each Mac pixel (default 2). The Mac desktop is the
  Windows work area divided by this, at least 640x480.
- Saved games and preferences go in `MacRogueData` next to the executable, or in `--data-dir`.
- The Command key is **Ctrl** (menus show `Ctrl+N`, and so on). Moving uses the usual Rogue keys
  (`h j k l y u b n`) or the Moves palette.
- The title menu accepts input as soon as startup finishes; unlike the original Macintosh program,
  startup does not wait for the intro music.

## Bring your own game files

This repository does not contain Mac Rogue. The game is not free software, so the build needs your own
copy of the original Mac Rogue 3.0 files, which are not committed here. Expected input:

- `mac_rogue.image_.sit`, the StuffIt archive of the 800K floppy, placed in the project folder (the default), or
- any other archive containing the same DiskCopy image, passed with `--source PATH`, or
- an already-extracted application resource fork (`MacRogue.rsrc`), passed with `--rsrc PATH`.

Nothing from the game is stored in the repository: the build reads your copy, writes the generated C
to `build/`, and embeds the resource fork in `macrogue.exe`. Do not commit or share those outputs.

## Building

Needs Python 3.10+ and MinGW-w64 gcc (found on `PATH`, through `CC`, or at
`C:\ProgramData\mingw64\mingw64\bin`).

    python -m venv .venv
    .venv\Scripts\pip install -r requirements.txt
    .venv\Scripts\python build.py            # add --clean to rebuild everything
    .venv\Scripts\python build.py --source "D:\copies\Mac Rogue.sit"

The build:

1. Unpacks the archive (StuffIt) with `unar` (downloaded to `tools/unar` on first use and
   checked against a SHA-256), reads the DiskCopy 4.2 floppy image with `machfs` and saves the
   application's resource fork as `build/MacRogue.rsrc`.
2. Recompiles the `CODE` resources (`recomp/`) into `build/gen/*.c`: one C function per 68k function,
   with `goto` for branches, and the Aztec C jump table, relocations and inline `switch` tables
   resolved at build time.
3. Compiles the generated code together with the Toolbox runtime (`runtime/`) and embeds the
   resource fork in the executable.

## Testing

    .venv\Scripts\python -m unittest discover -s tests -v

- The decoder is cross-checked against capstone, and the test also checks that all reachable code decodes.
- The runtime unit tests (`tests/unit_main.c`) cover regions, text drawing, dialogs and the string pool.
- Headless game runs drive the real game with scripts (title screen, new game, About box, save and load),
  plus a short windowed run and a check that every Toolbox trap the game can reach is implemented.

Developer options: `--headless` (no window; virtual time runs as fast as possible),
`--screen WxH` (a fixed Mac desktop size, for repeatable runs),
`--script FILE` (commands: `wait TICKS`, `type TEXT`, `key return|escape`, `cmd X`, `click X Y`,
`mousedown X Y`, `mousemove X Y`, `mouseup`, `menu MENUID ITEM`, `close TITLE`,
`resize TITLE W H`, `dumpwindows FILE`, `screenshot FILE.bmp`, `quit`; `menu`, `close` and `resize`
act as the native menu bar, close box and resize border do),
`--trace-traps` / `--trace-all` (log Toolbox calls to stderr) and `--list-traps`.
`tools/bmp2png.py` converts screenshots to PNG. `recomp/survey.py build/MacRogue.rsrc` lists the
traps the code uses.

## Git worktrees

`.worktreeinclude` prepares worktrees created by Buildmesh and other worktree-aware agent tools.
Buildmesh reads each non-comment line as a literal repository-root-relative file or directory path
(not a gitignore pattern) and copies existing paths into each new worktree. Here that supplies the
local game archive, the Python virtual environment, the cached `unar` tools and the local machine
notes. Missing paths are skipped, so another machine can still provide or regenerate them manually.

Generated outputs (`build/`, `macrogue.exe`), save data and crash dumps are deliberately not copied.
Buildmesh writes agent hook files such as `.devin/hooks.v1.json` into each worktree itself.

## Layout

| Path | Contents |
| --- | --- |
| `recomp/` | resource fork parser, 68k decoder, control-flow analysis, C emitter |
| `runtime/cpu.h`, `core.c` | 68k register file, flags, memory map, trap dispatch |
| `runtime/qd*.c` | QuickDraw: 1-bit to 32-bit drawing, regions, PICT, colour icons, bitmap fonts |
| `runtime/wm.c`, `menu.c`, `control.c`, `dialog.c`, `te.c`, `list.c` | Window, Menu, Control, Dialog, TextEdit and List Managers |
| `runtime/event.c`, `sound.c`, `file.c`, `sane.c`, `mm.c`, `rsrc.c`, `misc.c` | Events, Sound Manager (waveOut), File Manager, SANE floating point, memory and resources |
| `runtime/plat_win32.c` | the window, input, timing, clipboard, file dialogs and test scripts |
| `docs/` | Research notes: [randomness and seeding](docs/randomness.md), [dungeon/item/trap/monster generation](docs/dungeon-generation.md) |
