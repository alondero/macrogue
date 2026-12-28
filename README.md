# Mac Rogue for Windows (static recompilation)

`macrogue.exe` is Mac Rogue 3.0, a 1990s 68000 Macintosh game written in Aztec C, translated
ahead of time into C and linked with a reimplementation of the classic Macintosh Toolbox. No
emulator runs at play time: every 68000 function in the original application became a C function.

The shared recompiler and runtime are [Centris](https://github.com/alondero/centris), included
here as the `centris/` submodule. This repository keeps only the Mac Rogue-specific parts:
`game.toml`, the small runtime hook in `hooks.c`, tests, research notes and this README.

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
  startup does not wait for the intro music. That is a byte patch in `game.toml`, not a source
  patch in Centris.

## Bring your own game files

This repository does not contain Mac Rogue. The game is not free software, so the build needs your
own copy of the original Mac Rogue 3.0 files, which are not committed here. Expected input:

- `mac_rogue.image_.sit`, the StuffIt archive of the 800K floppy, placed in the project folder (the default);
- the same archive at another path, named in `game.local.toml`; or
- an archive passed once to the build with `--source PATH`.

A `game.local.toml` overriding the archive path looks like this:

```toml
[source]
archive = "D:/copies/mac_rogue.image_.sit"
```

`game.local.toml`, the archive, extracted resources, generated C, `macrogue.exe` and save data are
git-ignored. Do not commit or share any of them. After the archive has been unpacked once, the
extracted copy in `build/` is enough for later builds on the same machine.

## Building

Needs Windows, Python 3.11 or later, MinGW-w64 gcc (found on `PATH`, through `CC`, or at
`C:\ProgramData\mingw64\mingw64\bin`) and the MinGW-w64 SDL2 development files. Run these commands
from PowerShell:

```powershell
git submodule update --init --recursive
python -m venv .venv
.venv\Scripts\python -m pip install -r requirements.txt
.venv\Scripts\python -m centris build .            # add --clean to rebuild everything
.venv\Scripts\python -m centris build . --source "D:\copies\mac_rogue.image_.sit"
```

`requirements.txt` installs Centris in editable form from the submodule. Editable installation is
intentional: the C runtime is compiled directly from `centris/runtime`, so that directory must stay
in place. The build copies the SDL2 runtime library next to `macrogue.exe` automatically. If pip
leaves `centris/centris.egg-info` behind, that is a disposable setuptools build byproduct, not a
Centris change.

The build:

1. Unpacks the archive with The Unarchiver's `unar` (downloaded once into the Centris checkout and
   checked against a SHA-256), reads the floppy image with `machfs`, and saves the application's
   resource fork as `build/app.rsrc`.
2. Recompiles the 68000 `CODE` resources into `build/gen/*.c`: one C function per original
   function, with the Aztec C jump table, relocations and inline `switch` tables resolved at build
   time.
3. Compiles the generated code together with Centris's Toolbox runtime and `hooks.c`, and embeds
   the resource fork in `macrogue.exe`.

## Testing and lint

```powershell
.venv\Scripts\python -m unittest discover -s tests -p test_game.py -v
.venv\Scripts\python -m ruff check .
```

The suite covers:

- the 68000 decoder, cross-checked against Capstone, and decoding of all reachable code;
- the set of Toolbox traps the game can reach, compared with the executable's own `--list-traps`;
- C unit tests of the runtime, linked with this game's recompiled code and resources;
- headless game runs driven by scripts (title screen, new game, About box, options, save and load,
  quitting and large virtual desktops);
- windowed runs covering native windows, the menu bar, resizing and redraw latency;
- error handling for a missing original archive and reuse of the extracted resource fork.

Useful debugging options accepted by the executable include `--headless` (no window; virtual time),
`--screen WxH` (a fixed Mac desktop size), `--script FILE`, `--trace-traps` or `--trace-all` (log
Toolbox calls), `--trace-lag` and `--list-traps`. Script commands are documented in Centris's
`centris/docs/porting-guide.md`. `tools/bmp2png.py` converts screenshots to PNG.
`python -m centris survey .` lists the Toolbox calls the original code uses.

## Centris updates

Every day the "Update centris" workflow looks for a newer Centris that passed its own checks. It builds and tests the game with
it, and commits it to `main` if everything works. If not, the game keeps its version and an issue links to the failed run. It can
also be started by hand under Actions. Players get the update with the next release.

## Releases

The [releases page](https://github.com/alondero/macrogue/releases) has ready-made builds for Windows, Linux and Android. They leave out the
original's pictures, sounds, text and other data, so you need your own copy of `mac_rogue.image_.sit`:

1. Unpack the download.
2. Put `mac_rogue.image_.sit` in its folder, still packed.
3. Start the game. The first start reads your copy, which can take a minute.

On Android (5.0 or later, 64-bit ARM), install the `.apk` instead. It asks for `mac_rogue.image_.sit` when it first starts. Its icon is the
original's, the only picture from it that the app holds.

v0.0.1 predates these builds and holds only source code.

Maintainers publish a release with *Actions > Release > Run workflow*, which asks for a version tag such as `v1.0.0`. The
workflow builds and tests the game, checks that none of the original's data is in the executable, and checks that the
download plays like the ordinary build once completed. It takes the original from a private repository, which needs the
first two of these settings under *Settings > Secrets and variables > Actions*:

- the variable `ORIGINALS_REPO`: the private repository with `mac_rogue.image_.sit` in its root, as `owner/name`;
- the secret `ORIGINALS_PAT`: a fine-grained token that can only read the contents of that repository;
- the secret `ANDROID_KEYSTORE`: the key that signs the Android app, as a keystore file in base64;
- the secret `ANDROID_KEYSTORE_PASSWORD`: its password.

Make the keystore once and keep a copy of it: Android installs an update only if it has the same key.

```sh
keytool -genkeypair -keystore release.keystore -storetype PKCS12 -alias release -keyalg RSA -keysize 4096 -validity 20000 -dname "CN=release"
base64 -w0 release.keystore
```

**Do not share the result of an ordinary `centris build`: it contains the original's data.** To make a build you can
share, run `python -m centris package . v1.0.0` (needs `pip install pyinstaller`).

## Git worktrees

`.worktreeinclude` prepares worktrees created by Buildmesh and other worktree-aware agent tools.
Buildmesh reads each non-comment line as a literal repository-root-relative file or directory path
(not a gitignore pattern) and copies existing paths into each new worktree. Here that supplies the
local game archive and local machine notes. Missing paths are skipped, so another machine can still
provide them manually.

The virtual environment is deliberately not copied: an editable Centris installation records the
absolute path of its own checkout, so each worktree must create and install its own `.venv`.
Generated outputs (`build/`, `macrogue.exe`), save data, the original archive and crash dumps are
not committed.

## Layout

| Path | Contents |
| --- | --- |
| `centris/` | Centris submodule: the generic static recompiler and Toolbox runtime |
| `game.toml` | Mac Rogue's Centris configuration: names, source application, runtime settings and the intro-wait byte patch |
| `hooks.c` | Game-specific runtime behaviour Centris cannot know: close/menu choices break mouse-wait loops |
| `tests/test_game.py` | Recompiler checks, source-input checks, runtime unit-test driver and scripted game tests |
| `tests/unit_main.c` | C unit tests linked against the runtime and this game's resources |
| `tests/scripts/` | Hand-written scripts for driving the game manually |
| `docs/` | Research notes: [randomness and seeding](docs/randomness.md), [dungeon/item/trap/monster generation](docs/dungeon-generation.md) |
| `tools/bmp2png.py` | Screenshot conversion helper |
| `tools/bump_centris.py` | Bumps the `centris/` submodule, rebuilds cleanly, and runs tests and `ruff` |

Centris stays generic. Do not add Mac Rogue names, files or tests to the submodule; game-specific
behaviour belongs in `game.toml` or `hooks.c`.

## Licence

The code in this repository is released under the MIT licence; see [LICENSE](LICENSE). The licence does not cover
Mac Rogue itself, which belongs to its owners and is not included. This project is not affiliated with or
endorsed by them or by Apple Inc.
