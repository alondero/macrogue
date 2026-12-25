"""Put a finished build into dist/ as a release archive: .zip on Windows, .tar.gz on Linux.

    python tools/package.py v1.0.0
"""
import os
import shutil
import sys
import tarfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "centris"))

from centris import config  # noqa: E402

PLAY = """{name} {version}

Start {exe}. Keep the {data} folder next to it: it holds the game's documents and your saves.
{linux}
Options: --scale N (screen pixels per Mac pixel), --data-dir DIR. The Command key is Ctrl.
"""
LINUX = """
Needs SDL 2, FreeType, fontconfig, and zenity or kdialog for the Open and Save dialogs. On Debian and Ubuntu:
    sudo apt-get install libsdl2-2.0-0 libfreetype6 fontconfig zenity
"""


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    version = sys.argv[1]
    game = config.load(ROOT)
    windows = os.name == "nt"
    exe = game.exe_path
    data = os.path.join(ROOT, game.data_dir)
    if not os.path.exists(exe):
        sys.exit(f"{exe} is missing: build first")
    slug = os.path.splitext(os.path.basename(exe))[0]
    folder = f"{slug}-{version}-{'windows' if windows else 'linux'}-x64"
    dist = os.path.join(ROOT, "dist")
    stage = os.path.join(dist, folder)
    shutil.rmtree(stage, ignore_errors=True)
    os.makedirs(stage)
    shutil.copy2(exe, stage)
    dll = os.path.join(ROOT, "SDL2.dll")
    if windows and os.path.exists(dll):
        shutil.copy2(dll, stage)
    if os.path.isdir(data):
        shutil.copytree(data, os.path.join(stage, game.data_dir))
    else:
        os.makedirs(os.path.join(stage, game.data_dir))
    with open(os.path.join(stage, "README.txt"), "w", encoding="utf-8", newline="\r\n" if windows else "\n") as f:
        f.write(PLAY.format(name=game.name, version=version, exe=os.path.basename(exe), data=game.data_dir,
                            linux="" if windows else LINUX))
    if windows:
        out = stage + ".zip"
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            for base, dirs, files in os.walk(stage):
                for n in sorted(files):
                    path = os.path.join(base, n)
                    z.write(path, os.path.relpath(path, dist))
                if not dirs and not files:
                    z.write(base, os.path.relpath(base, dist))
    else:
        out = stage + ".tar.gz"
        with tarfile.open(out, "w:gz") as t:
            t.add(stage, folder)
    print(out)


if __name__ == "__main__":
    main()
