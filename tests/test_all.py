"""Test suite: decoder cross-check, runtime unit tests and headless game runs.

    python -m unittest discover -s tests -v
"""
import os
import shutil
import struct
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
sys.path.insert(0, os.path.join(ROOT, "recomp"))

import build  # noqa: E402

RSRC = os.path.join(ROOT, "build", "MacRogue.rsrc")
EXE = os.path.join(ROOT, "macrogue.exe")
UNIT_EXE = os.path.join(ROOT, "build", "unit_tests.exe")
SCRIPTS = os.path.join(ROOT, "tests", "scripts")


def read_rsrc():
    with open(RSRC, "rb") as f:
        return f.read()


TEST_DATA = os.path.join(ROOT, "build", "test_data")


def run_game(script, timeout=60, headless=True, data_dir=TEST_DATA):
    args = [EXE, "--headless"] if headless else [EXE]
    args += ["--script", script, "--data-dir", data_dir]
    return subprocess.run(args, capture_output=True, text=True, timeout=timeout, cwd=ROOT)


def read_bmp(path):
    with open(path, "rb") as f:
        data = f.read()
    off, w, h = struct.unpack_from("<I", data, 10)[0], *struct.unpack_from("<ii", data, 18)
    return w, abs(h), data[off:]


def pixel_counts(path, left, top, right, bottom):
    """Colour histogram (as 0xRRGGBB) of a screen rectangle of a 24-bit bottom-up screenshot."""
    w, h, px = read_bmp(path)
    stride = (w * 3 + 3) & ~3
    counts = {}
    for y in range(top, bottom):
        row = (h - 1 - y) * stride
        for x in range(left, right):
            b, g, r = px[row + x * 3:row + x * 3 + 3]
            c = (r << 16) | (g << 8) | b
            counts[c] = counts.get(c, 0) + 1
    return counts


def run_script(name, lines, **kw):
    path = os.path.join(ROOT, "build", name)
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    return run_game(path, **kw)


class DecoderTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build.ensure_rsrc()

    def test_lengths_match_capstone(self):
        import capstone
        from analyze import Analysis
        from program import Program
        prog = Program(read_rsrc())
        funcs = Analysis(prog).run()
        md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_M68K_020 | capstone.CS_MODE_BIG_ENDIAN)
        mismatches = []
        checked = 0
        for f in funcs.values():
            for a, ins in f.insns.items():
                if ins.op == "aline":
                    continue
                seg = prog.segment_at(a)
                code = bytes(seg.data[a - seg.base:a - seg.base + 10])
                dis = next(md.disasm(code, a), None)
                if dis is None:
                    continue
                checked += 1
                if dis.size != ins.length:
                    mismatches.append(f"{a:06x}: ours {ins.length} capstone {dis.size} {dis.mnemonic} {dis.op_str}")
        self.assertGreater(checked, 20000)
        self.assertEqual(mismatches[:20], [])

    def test_all_code_decodes(self):
        from analyze import Analysis
        from program import Program
        funcs = Analysis(Program(read_rsrc())).run()
        errors = {hex(a): e for f in funcs.values() for a, e in f.errors.items()}
        self.assertEqual(errors, {})


class RuntimeUnitTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build.build(exe=UNIT_EXE, main_src=os.path.join(ROOT, "tests", "unit_main.c"))

    def test_unit_suite(self):
        r = subprocess.run([UNIT_EXE], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stderr)


class SourceTest(unittest.TestCase):
    def test_missing_archive_explains_what_to_provide(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(SystemExit) as cm:
                build.ensure_rsrc(source=os.path.join(tmp, "nope.sit"), out=os.path.join(tmp, "MacRogue.rsrc"))
        self.assertIn("mac_rogue.image_.sit", str(cm.exception))
        self.assertIn("--source", str(cm.exception))

    def test_rsrc_option_is_copied_without_the_archive(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            given = os.path.join(tmp, "given.rsrc")
            with open(given, "wb") as f:
                f.write(b"rsrc-bytes")
            out = os.path.join(tmp, "out", "MacRogue.rsrc")
            build.ensure_rsrc(source=os.path.join(tmp, "nope.sit"), rsrc_file=given, out=out)
            with open(out, "rb") as f:
                self.assertEqual(f.read(), b"rsrc-bytes")


class GameTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build.build()

    def test_reaches_event_loop_and_draws(self):
        shot = os.path.join(ROOT, "build", "smoke.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("smoke_script.txt", ["wait 1200", "screenshot build/smoke.bmp", "quit"])
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        self.assertTrue(os.path.exists(shot))
        w, h, px = read_bmp(shot)
        self.assertEqual((w, h), (640, 480))
        self.assertGreater(len(set(px[i:i + 3] for i in range(0, len(px), 3 * 97))), 4)

    def test_new_game_shows_status_and_messages(self):
        shot = os.path.join(ROOT, "build", "newgame.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("newgame_script.txt", [
            "wait 1200", "cmd n", "wait 60", "click 226 164", "wait 60", "click 154 305", "wait 600",
            "type Z", "wait 120", "screenshot build/newgame.bmp", "quit"])
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        status_labels = pixel_counts(shot, 420, 160, 470, 300).get(0xDD0806, 0)
        self.assertGreater(status_labels, 200, "status window labels (Level, Gold, ...) missing")
        message_text = pixel_counts(shot, 2, 342, 386, 380).get(0x0000D4, 0)
        self.assertGreater(message_text, 100, "'unknown command' missing from the message window")

    def test_about_box_opens_from_apple_menu(self):
        shot = os.path.join(ROOT, "build", "about_test.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("about_script.txt", [
            "wait 1200", "mousedown 25 10", "wait 5", "mousemove 40 28", "wait 5", "mouseup", "wait 120",
            "screenshot build/about_test.bmp", "quit"])
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        black_panel = pixel_counts(shot, 30, 200, 340, 300).get(0x000000, 0)
        self.assertGreater(black_panel, 15000, "About box text panel not drawn")

    def test_every_reachable_trap_is_implemented(self):
        from analyze import Analysis
        from program import Program
        from survey import trap_uses
        from traps import trap_name
        an = Analysis(Program(read_rsrc()))
        used = trap_uses(an, an.run())
        out = subprocess.run([EXE, "--list-traps"], capture_output=True, text=True, timeout=30).stdout
        registered = {int(x, 16) for x in out.split()}
        normal = lambda t: t if t & 0x0800 else 0xA000 | (t & 0xFF)  # noqa: E731
        missing = sorted(f"{t:04X} {trap_name(t)}" for t in used if normal(t) not in registered)
        self.assertEqual(missing, [])

    def test_saved_game_loads_in_a_new_session(self):
        data = os.path.join(ROOT, "build", "save_test_data")
        shutil.rmtree(data, ignore_errors=True)
        new_game = ["wait 1200", "cmd n", "wait 60", "click 226 164", "wait 60", "click 154 305", "wait 600"]
        r = run_script("save_script.txt", new_game + [
            "type kkkhhh", "wait 120", "cmd s", "wait 300", "screenshot build/saved.bmp", "quit"], data_dir=data)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        self.assertTrue(os.path.exists(os.path.join(data, "rogue.save")))
        r = run_script("load_script.txt", ["wait 1200", "cmd o", "wait 600", "screenshot build/loaded.bmp", "quit"],
                       data_dir=data)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        map_area = (2, 40, 380, 290)
        saved = pixel_counts(os.path.join(ROOT, "build", "saved.bmp"), *map_area)
        loaded = pixel_counts(os.path.join(ROOT, "build", "loaded.bmp"), *map_area)
        differing = sum(abs(saved.get(c, 0) - loaded.get(c, 0)) for c in set(saved) | set(loaded))
        self.assertLess(differing, 3000, "restored map differs from the saved one")

    def test_windowed_mode_follows_script(self):
        shot = os.path.join(ROOT, "build", "windowed.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("windowed_script.txt", ["wait 60", "screenshot build/windowed.bmp", "quit"],
                       headless=False, timeout=30)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        self.assertTrue(os.path.exists(shot))


if __name__ == "__main__":
    unittest.main()
