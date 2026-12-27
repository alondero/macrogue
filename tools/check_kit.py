"""Check what can be checked without the original game: the settings load, hooks compile, and a build
without the game stops by asking for it.

    python tools/check_kit.py
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "centris"))

from centris import build, config, layout  # noqa: E402

PPC = False


def check_hooks(game):
    with tempfile.TemporaryDirectory() as tmp:
        with open(os.path.join(tmp, "layout.h"), "w", encoding="utf-8") as f:
            f.write(layout.Layout().c_header())
        for hook in game.hooks:
            subprocess.run([build.find_gcc(), "-std=gnu11", *build.RUNTIME_FLAGS, "-fsyntax-only", "-I", build.RUNTIME,
                            "-I", tmp, f"-DRT_CPU_PPC={int(PPC)}", game.path(hook)], check=True)
            print(f"{hook} compiles")


def check_missing_game():
    env = {k: v for k, v in os.environ.items() if k != "CENTRIS_SOURCE"}
    r = subprocess.run([sys.executable, "-m", "centris", "build", ".", "--source", "not-here.sit"], cwd=ROOT, env=env,
                       capture_output=True, text=True)
    output = r.stdout + r.stderr
    if r.returncode == 0 or "source not found" not in output:
        sys.exit("A build without the original game should ask for it, but printed:\n" + output)
    print("a build without the original game asks for it")


def main():
    game = config.load(ROOT)
    print(f"game.toml: {game.name}")
    check_hooks(game)
    check_missing_game()


if __name__ == "__main__":
    main()
