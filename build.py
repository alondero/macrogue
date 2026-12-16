"""Build macrogue.exe: extract the app's resource fork, recompile its 68k code to C,
then compile the generated code together with the Toolbox runtime.

    python build.py            # incremental build
    python build.py --clean    # rebuild everything
"""
import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(ROOT, "build")
GEN = os.path.join(BUILD, "gen")
OBJ = os.path.join(BUILD, "obj")
RUNTIME = os.path.join(ROOT, "runtime")
ARCHIVE = os.path.join(ROOT, "mac_rogue.image_.sit")
RSRC = os.path.join(BUILD, "MacRogue.rsrc")
EXE = os.path.join(ROOT, "macrogue.exe")

sys.path.insert(0, os.path.join(ROOT, "recomp"))


def find_gcc():
    for cand in (os.environ.get("CC"), shutil.which("gcc"), r"C:\ProgramData\mingw64\mingw64\bin\gcc.exe"):
        if cand and os.path.exists(cand):
            return cand
    sys.exit("gcc (MinGW-w64) not found: set CC or add it to PATH")


def find_sdl2():
    candidates = []
    if os.environ.get("SDL2_DIR"):
        candidates.append(os.environ["SDL2_DIR"])
    candidates += [r"C:\msys64\mingw64", r"C:\ProgramData\mingw64\mingw64"]
    for root in candidates:
        inc = os.path.join(root, "include", "SDL2")
        lib = os.path.join(root, "lib")
        dll = os.path.join(root, "bin", "SDL2.dll")
        if os.path.exists(os.path.join(inc, "SDL.h")) and os.path.exists(os.path.join(lib, "libSDL2.dll.a")):
            return {"include": inc, "lib": lib, "dll": dll}
    sys.exit("SDL2 not found: install mingw-w64 SDL2 or set SDL2_DIR to its prefix")


def copy_sdl2_dll(exe, sdl):
    if not os.path.exists(sdl["dll"]):
        return
    dest = os.path.join(os.path.dirname(os.path.abspath(exe)), "SDL2.dll")
    if os.path.abspath(sdl["dll"]) != os.path.abspath(dest):
        shutil.copyfile(sdl["dll"], dest)


COMMON = ["-std=gnu11", "-O3", "-g", "-fno-strict-aliasing", "-I", RUNTIME, "-I", GEN]
RUNTIME_FLAGS = ["-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-missing-field-initializers", "-Wno-sign-compare", "-Wno-format-truncation", "-Werror"]
GEN_FLAGS = ["-w"]
LIBS = ["-lgdi32", "-lcomdlg32", "-lwinmm", "-luser32", "-Wl,--stack,67108864"]


def newest_mtime(paths):
    return max((os.path.getmtime(p) for p in paths if os.path.exists(p)), default=0)


def compile_one(gcc, src, obj, flags, deps):
    if os.path.exists(obj) and os.path.getmtime(obj) >= newest_mtime([src] + deps):
        return None
    cmd = [gcc] + COMMON + flags + ["-c", src, "-o", obj]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        return f"{os.path.basename(src)}:\n{r.stdout}{r.stderr}"
    if r.stderr.strip():
        print(r.stderr.strip())
    return None


MISSING_SOURCE = """The game's files are not in this repository. Put your copy of the original
Mac Rogue 3.0 StuffIt archive (mac_rogue.image_.sit) in the project folder, or point the build at it:

    python build.py --source PATH_TO_ARCHIVE
    python build.py --rsrc PATH_TO_APPLICATION_RESOURCE_FORK   (an already-extracted MacRogue.rsrc)
"""


def ensure_rsrc(source=ARCHIVE, rsrc_file=None, out=RSRC):
    """Make sure out (the game's resource fork) exists, from an extracted file or the original archive."""
    if os.path.exists(out):
        return out
    if rsrc_file:
        if not os.path.exists(rsrc_file):
            sys.exit(f"resource fork not found: {rsrc_file}\n")
        os.makedirs(os.path.dirname(out), exist_ok=True)
        shutil.copyfile(rsrc_file, out)
        return out
    if not os.path.exists(source):
        sys.exit(f"source archive not found: {source}\n\n{MISSING_SOURCE}")
    from extract import extract_app_rsrc
    data = extract_app_rsrc(source)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "wb") as f:
        f.write(data)
    return out


def build(clean=False, extra_objs=(), exe=EXE, main_src=None, source=ARCHIVE, rsrc_file=None, backend=None):
    gcc = find_gcc()
    backend = backend or os.environ.get("MACROGUE_BACKEND", "sdl2")
    if backend not in ("sdl2", "win32"):
        sys.exit(f"unknown backend {backend!r}: use sdl2 or win32")
    sdl = find_sdl2() if backend == "sdl2" else None
    runtime_flags = RUNTIME_FLAGS + (["-I", sdl["include"]] if sdl else [])
    link_libs = (["-L", sdl["lib"], "-lmingw32", "-lSDL2main", "-lSDL2"] if sdl else []) + LIBS
    if clean and os.path.isdir(BUILD):
        for sub in (GEN, OBJ):
            shutil.rmtree(sub, ignore_errors=True)
    os.makedirs(OBJ, exist_ok=True)
    ensure_rsrc(source, rsrc_file)
    from main import generate
    generate(RSRC, GEN)

    headers = [os.path.join(RUNTIME, f) for f in os.listdir(RUNTIME) if f.endswith((".h", ".inc"))]
    headers += [os.path.join(GEN, f) for f in os.listdir(GEN) if f.endswith(".h")]
    jobs = []
    for f in sorted(os.listdir(RUNTIME)):
        if f.endswith(".c") and (main_src is None or f != "main.c"):
            if backend == "sdl2" and f == "plat_win32.c":
                continue
            if backend == "win32" and f == "plat_sdl.c":
                continue
            jobs.append((os.path.join(RUNTIME, f), os.path.join(OBJ, "rt_" + f[:-2] + ".o"), runtime_flags, headers))
    for f in sorted(os.listdir(GEN)):
        if f.endswith(".c") or f.endswith(".S"):
            deps = headers + ([RSRC] if f.endswith(".S") else [])
            jobs.append((os.path.join(GEN, f), os.path.join(OBJ, "gen_" + os.path.splitext(f)[0] + ".o"), GEN_FLAGS, deps))
    if main_src:
        jobs.append((main_src, os.path.join(OBJ, "main_" + os.path.basename(main_src)[:-2] + ".o"), RUNTIME_FLAGS, headers))
    errors = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        for err in ex.map(lambda j: compile_one(gcc, *j), jobs):
            if err:
                errors.append(err)
    if errors:
        print("\n".join(errors))
        sys.exit("compile failed")
    objs = [j[1] for j in jobs] + list(extra_objs)
    gui = ["-mwindows"] if main_src is None else []  # the game opens no console window; unit tests do
    r = subprocess.run([gcc, "-o", exe] + objs + link_libs + gui, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        sys.exit("link failed")
    if sdl:
        copy_sdl2_dll(exe, sdl)
    return exe


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--clean", action="store_true", help="rebuild everything, not just what changed")
    ap.add_argument("--source", default=ARCHIVE, help="the original StuffIt archive (default: mac_rogue.image_.sit)")
    ap.add_argument("--rsrc", help="an already-extracted application resource fork, used instead of --source")
    ap.add_argument("--backend", choices=("sdl2", "win32"), help="native window backend (default: sdl2)")
    a = ap.parse_args()
    print("built", build(clean=a.clean, source=a.source, rsrc_file=a.rsrc, backend=a.backend))
