"""Put this project and its pinned Centris checkout into dist/ as one archive, without any game files.

    python tools/source_kit.py v1.0.0

Only files committed to git are packed, so local game archives, builds and saves cannot get in. A committed
file that looks like original game content stops the packaging.
"""
import io
import os
import re
import subprocess
import sys
import tomllib
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME_CONTENT = (".sit", ".sea", ".hqx", ".cpt", ".zip", ".dsk", ".img", ".image", ".iso", ".toast", ".rsrc", ".bin",
                ".exe", ".dll", ".bmp", ".data", ".macfinder")


def committed(repo):
    """The committed files of a repository as {path: contents}."""
    data = subprocess.run(["git", "archive", "--format=zip", "HEAD"], cwd=repo, check=True, capture_output=True).stdout
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        return {n: z.read(n) for n in z.namelist() if not n.endswith("/")}


def main():
    if len(sys.argv) != 2 or not re.fullmatch(r"v\d+\.\d+\.\d+", sys.argv[1]):
        sys.exit(__doc__)
    with open(os.path.join(ROOT, "game.toml"), "rb") as f:
        slug = tomllib.load(f)["game"]["exe"]
    centris = os.path.join(ROOT, "centris")
    if not os.path.exists(os.path.join(centris, "pyproject.toml")):
        sys.exit("The centris submodule is empty: run git submodule update --init")
    pinned = subprocess.run(["git", "rev-parse", "HEAD:centris"], cwd=ROOT, check=True, capture_output=True, text=True).stdout
    actual = subprocess.run(["git", "rev-parse", "HEAD"], cwd=centris, check=True, capture_output=True, text=True).stdout
    if pinned != actual:
        sys.exit("The centris submodule is not at the committed version: run git submodule update")

    files = {**committed(ROOT), **{f"centris/{n}": d for n, d in committed(centris).items()}}
    suspect = [n for n in files if n.lower().endswith(GAME_CONTENT)]
    if suspect:
        sys.exit("These committed files look like game content: " + ", ".join(suspect))

    folder = f"{slug}-{sys.argv[1]}-source"
    out = os.path.join(ROOT, "dist", folder + ".zip")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for name in sorted(files):
            z.writestr(f"{folder}/{name}", files[name])
    print(out)


if __name__ == "__main__":
    main()
