"""Bump the centris submodule, rebuild cleanly, and run checks.

    python tools/bump_centris.py [REF] [--dry-run] [--install] [--branch] [--commit]

Examples:
    python tools/bump_centris.py
    python tools/bump_centris.py origin/main --dry-run
    python tools/bump_centris.py v1.2.3 --branch --commit
"""
import argparse
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CENTRIS = os.path.join(ROOT, "centris")
PACKAGING_FILES = ("pyproject.toml", "setup.py", "setup.cfg", "requirements.txt")


def run(cmd, *, cwd=None, check=True):
    print(f"> {' '.join(cmd)}", flush=True)
    return subprocess.run(cmd, cwd=ROOT if cwd is None else cwd, check=check)


def capture(cmd, *, cwd=None):
    return subprocess.run(
        cmd,
        cwd=ROOT if cwd is None else cwd,
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    ).stdout.strip()


def venv_python():
    for rel in (os.path.join(".venv", "Scripts", "python.exe"), os.path.join(".venv", "bin", "python")):
        path = os.path.join(ROOT, rel)
        if os.path.exists(path):
            return path
    sys.exit(
        "Virtual environment not found (.venv). Create it first:\n"
        "  python -m venv .venv\n"
        "  .venv\\Scripts\\python -m pip install -r requirements.txt"
    )


def ensure_clean(repo, label):
    status = capture(["git", "status", "--porcelain", "--untracked-files=no"], cwd=repo)
    if status:
        sys.exit(f"{label} has uncommitted tracked changes:\n{status}")


def packaging_changed(old_sha, new_sha):
    diff = capture(["git", "diff", "--name-only", old_sha, new_sha], cwd=CENTRIS)
    if not diff:
        return False
    return any(line in PACKAGING_FILES for line in diff.splitlines())


def main(argv=None):
    parser = argparse.ArgumentParser(description="Bump the centris submodule and verify Mac Rogue against it.")
    parser.add_argument("ref", nargs="?", default="origin/main", help="Git ref/commit/tag in centris (default: origin/main)")
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Fetch and show incoming centris commits without modifying working tree or submodule pointer",
    )
    parser.add_argument("--install", action="store_true", help="Force pip install -r requirements.txt")
    parser.add_argument("--branch", action="store_true", help="Create and switch to bump/centris-<short-sha>")
    parser.add_argument("--commit", action="store_true", help="Stage and commit the updated centris pointer on success")
    args = parser.parse_args(argv)

    if not args.dry_run:
        ensure_clean(ROOT, "Repository")

    if not os.path.exists(os.path.join(CENTRIS, ".git")):
        if args.dry_run:
            sys.exit("centris submodule is not initialized. Run: git submodule update --init --recursive")
        run(["git", "submodule", "update", "--init", "--recursive"])

    if not args.dry_run:
        ensure_clean(CENTRIS, "centris submodule")

    try:
        old_sha = capture(["git", "rev-parse", "HEAD"], cwd=CENTRIS)
        run(["git", "fetch", "--tags", "origin"], cwd=CENTRIS)
        new_sha = capture(["git", "rev-parse", f"{args.ref}^{{commit}}"], cwd=CENTRIS)
    except subprocess.CalledProcessError as exc:
        detail = (exc.stderr or "").strip() if isinstance(exc.stderr, str) else ""
        msg = f"Git command failed ({' '.join(exc.cmd)})"
        if detail:
            msg += f": {detail}"
        sys.exit(msg)

    old_short = old_sha[:8]
    new_short = new_sha[:8]

    if old_sha == new_sha:
        print(f"centris is already at {args.ref} ({new_short}).")
        return 0

    log = capture(["git", "log", "--oneline", f"{old_sha}..{new_sha}"], cwd=CENTRIS)
    print(f"\ncentris {old_short} -> {new_short}:")
    print(log or "(no forward commits; ref is behind or diverged from current HEAD)")

    if args.dry_run:
        return 0

    py = venv_python()
    need_install = args.install or packaging_changed(old_sha, new_sha)

    if args.branch:
        branch_name = f"bump/centris-{new_short}"
        try:
            run(["git", "checkout", "-b", branch_name])
        except subprocess.CalledProcessError:
            sys.exit(f"Could not create branch '{branch_name}'.")

    run(["git", "checkout", new_sha], cwd=CENTRIS)

    steps = []
    if need_install:
        steps.append(("pip install", [py, "-m", "pip", "install", "-r", "requirements.txt"]))
    steps.extend([
        ("clean build", [py, "-m", "centris", "build", ".", "--clean"]),
        ("tests", [py, "-m", "unittest", "discover", "-s", "tests", "-p", "test_game.py", "-v"]),
        ("ruff", [py, "-m", "ruff", "check", "."]),
    ])

    for label, cmd in steps:
        print(f"\n=== {label} ===", flush=True)
        result = run(cmd, check=False)
        if result.returncode != 0:
            print(
                f"\nFAILED at '{label}' (exit {result.returncode}).\n"
                f"centris is checked out at {new_short} so you can fix compatibility in\n"
                "game.toml, hooks.c, or tests/ and re-run.\n"
                f"To roll back instead: git -C centris checkout {old_sha}",
                file=sys.stderr,
            )
            return result.returncode

    if args.commit:
        run(["git", "add", "centris"])
        subject = f"chore: bump centris to {new_short}"
        body = f"Update centris from {old_short} to {new_short}.\n\n{log}" if log else f"Update centris from {old_short} to {new_short}."
        run(["git", "commit", "-m", subject, "-m", body])

    print(
        f"\n=== Ready for PR ===\n"
        f"Bump centris: {old_short} -> {new_short}\n"
        + (f"\n{log}\n" if log else "")
        + ("\nNext: git push -u origin HEAD  and open a PR." if args.commit else "\nNext: git add centris  (or re-run with --commit), push a branch, and open a PR.")
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
