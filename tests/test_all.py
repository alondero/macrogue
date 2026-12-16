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


def run_game(script, timeout=60, headless=True, data_dir=TEST_DATA, extra_args=()):
    args = [EXE, "--headless"] if headless else [EXE]
    args += ["--script", script, "--data-dir", data_dir, *extra_args]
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


def pixel_at(path, x, y):
    """One pixel (as 0xRRGGBB) of a 24-bit bottom-up screenshot."""
    return pixel_counts(path, x, y, x + 1, y + 1).popitem()[0]


def crop(path, left, top, right, bottom):
    """The pixels of a screen rectangle, row by row, for comparing screenshots."""
    w, h, px = read_bmp(path)
    stride = (w * 3 + 3) & ~3
    return b"".join(px[(h - 1 - y) * stride + left * 3:(h - 1 - y) * stride + right * 3] for y in range(top, bottom))


NEW_GAME = ["wait 1200", "cmd n", "wait 60", "click 226 164", "wait 60", "click 154 305", "wait 600"]


def read_window_dump(path):
    """The native windows listed by the script command dumpwindows, as dicts of their fields."""
    with open(path, encoding="utf-8") as f:
        return [dict(field.split("=", 1) for field in line.rstrip("\n").split("|")) for line in f if line.strip()]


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
        self.assertRegex(r.stderr, r"\d+ checks, 0 failures", "the suite stopped before its summary")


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

    def test_new_game_can_start_without_waiting_for_the_intro(self):
        shot = os.path.join(ROOT, "build", "intro_skip.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("intro_skip_script.txt", [
            "wait 1", "cmd n", "wait 60", "click 226 164", "wait 60", "click 154 305", "wait 600",
            "screenshot build/intro_skip.bmp", "quit"])
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        status_labels = pixel_counts(shot, 420, 160, 470, 300).get(0xDD0806, 0)
        self.assertGreater(status_labels, 200, "new game did not start one tick after startup")

    def test_windowed_movement_redraws_within_one_tick(self):
        """A movement key in a real windowed run finishes its redraw within one 60 Hz tick."""
        data = os.path.join(ROOT, "build", "lag_test_data")
        shutil.rmtree(data, ignore_errors=True)
        r = run_script("lag_save_script.txt", [
            "wait 1", "cmd n", "wait 60", "click 226 164", "wait 60", "click 154 305", "wait 300",
            "cmd s", "wait 60", "quit"], data_dir=data)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        self.assertTrue(os.path.exists(os.path.join(data, "rogue.save")))

        map_area = (2, 40, 380, 290)
        before_shot = os.path.join(ROOT, "build", "lag_move_before.bmp")
        after_shot = os.path.join(ROOT, "build", "lag_move_after.bmp")
        report = os.path.join(ROOT, "build", "lag_move_report.txt")
        for path in (before_shot, after_shot, report):
            if os.path.exists(path):
                os.remove(path)
        r = run_script("lag_move_script.txt", [
            "wait 1", "cmd o", "wait 300", "key right", "wait 60", "key left", "wait 60",
            "screenshot build/lag_move_before.bmp", "key right", "wait 60",
            "lagreport build/lag_move_report.txt", "screenshot build/lag_move_after.bmp", "quit"],
            headless=False, timeout=60, data_dir=data, extra_args=("--screen", "640x480"))
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        self.assertTrue(crop(before_shot, *map_area) != crop(after_shot, *map_area),
                        "the movement key did not change the map")
        with open(report, encoding="utf-8") as f:
            values = dict(line.split("=", 1) for line in f.read().splitlines())
        self.assertLess(float(values["wall_ms"]), 1000 / 60,
                        "movement redraw took longer than one tick")

    def test_about_box_opens_from_apple_menu(self):
        shot = os.path.join(ROOT, "build", "about_test.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("about_script.txt", ["wait 1200", "menu 1 1", "wait 120", "screenshot build/about_test.bmp", "quit"])
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        black_panel = pixel_counts(shot, 30, 200, 340, 300).get(0x000000, 0)
        self.assertGreater(black_panel, 15000, "About box text panel not drawn")

    def test_closing_the_map_window_asks_before_quitting(self):
        shot = os.path.join(ROOT, "build", "close_test.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("close_script.txt", NEW_GAME + ["close Mac Rogue", "wait 120", "screenshot build/close_test.bmp",
                                                       "quit"])
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        dialog_panel = pixel_counts(shot, 40, 85, 290, 165).get(0xF0F0F0, 0)
        self.assertGreater(dialog_panel, 15000, "'Do you really want to quit?' dialog missing")

    def test_quitting_without_saving_quit_or_close_finishes_exit(self):
        for n, action in enumerate(("close Mac Rogue", "cmd q")):
            with self.subTest(action=action):
                data = os.path.join(ROOT, "build", f"quit_test_data_{n}")
                shutil.rmtree(data, ignore_errors=True)
                lines = NEW_GAME + [
                    "type s", "wait 120", "cmd q",
                    "waitdialog 259 86",
                    "click 115 145",
                    "waitdialog 270 116",
                    "click 267 190",
                    "waitdialog 474 267 3600",
                    "click 382 298",
                    "waitpixel 140 148 0000d4", "waitpixel 175 148 0000d4",
                    "waitpixel 210 148 0000d4", "waitpixel 260 146 0000d4", action, "wait 30"]
                r = run_script(f"quit_without_save_script_{n}.txt", lines, data_dir=data)
                self.assertEqual(r.returncode, 0, r.stderr[-3000:])
                self.assertNotIn("script: finished", r.stderr, "the score screen did not finish quitting")

    def test_map_window_can_grow_across_a_large_desktop(self):
        shot = os.path.join(ROOT, "build", "big_map.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("big_map_script.txt", NEW_GAME + ["resize Mac Rogue 1180 640", "wait 120",
                                                         "screenshot build/big_map.bmp", "quit"],
                       extra_args=("--screen", "1200x700"))
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        w, h, _ = read_bmp(shot)
        self.assertEqual((w, h), (1200, 700))
        far_side = pixel_counts(shot, 700, 100, 1150, 600)
        self.assertLess(far_side.get(0x808080, 0), 1000, "map does not reach past the old 640x480 screen")
        self.assertGreater(len(far_side), 3)

    def test_map_window_spans_a_4k_desktop(self):
        """A 3840x2160 desktop at the default 2x scale: the map grows to its full width and the
        dungeon's full height (the game allows at most 752 rows of pixels)."""
        shot = os.path.join(ROOT, "build", "wide_map.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("wide_map_script.txt", NEW_GAME + ["resize Mac Rogue 1900 1000", "wait 120",
                                                          "screenshot build/wide_map.bmp", "quit"],
                       extra_args=("--screen", "1920x1040"))
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        far_corner = pixel_counts(shot, 1500, 600, 1880, 780)
        self.assertLess(far_corner.get(0x808080, 0), 1000, "map did not grow across the desktop")
        self.assertLess(far_corner.get(0xFFFFFF, 0), 10000, "map grew but the game did not draw it")
        self.assertNotIn("Memory", r.stderr)

    def test_sprite_size_popup_drops_down_like_a_windows_list(self):
        """Options > Sprite Size (32, 24 or 16 pixels, 32 to start). The list drops down below
        the control: a click opens it for a second click, a click elsewhere or Escape picks
        nothing, a press dragged onto an item picks it, and it opens again each time."""
        control = (346, 288, 494, 305)
        item_v = lambda n: 306 + 1 + (n - 1) * 16 + 8
        shots = [os.path.join(ROOT, "build", f"popup_{i}.bmp") for i in range(5)]
        for s in shots:
            if os.path.exists(s):
                os.remove(s)
        data = os.path.join(ROOT, "build", "td_popup")
        shutil.rmtree(data, ignore_errors=True)
        r = run_script("popup_script.txt", [
            "wait 1200", "menu 2 4", "wait 60", "screenshot build/popup_0.bmp",
            "mousedown 420 296", "mouseup", "wait 10", f"click 420 {item_v(2)}", "wait 30",
            "screenshot build/popup_1.bmp",
            "mousedown 420 296", "mouseup", "wait 10", "click 330 330", "wait 30",
            "screenshot build/popup_2.bmp",
            "mousedown 420 296", f"mousemove 420 {item_v(3)}", "mouseup", "wait 30",
            "screenshot build/popup_3.bmp",
            "mousedown 420 296", "mouseup", "wait 10", "key escape", "wait 30",
            "screenshot build/popup_4.bmp", "quit"], data_dir=data)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        start, picked, cancelled, dragged, escaped = (crop(s, *control) for s in shots)
        self.assertTrue(picked != start, "a click then a click on 24 x 24 did not pick it")
        self.assertTrue(cancelled == picked, "a click away from the open list changed the size")
        self.assertTrue(dragged not in (start, picked), "dragging onto 16 x 16 did not pick it")
        self.assertTrue(escaped == dragged, "Escape on the open list changed the size")

    def test_options_dialog_uses_a_platform_style_control_theme(self):
        """Dialogs use the neutral desktop control theme rather than the Macintosh black-and-white one."""
        shot = os.path.join(ROOT, "build", "options_theme.bmp")
        if os.path.exists(shot):
            os.remove(shot)
        r = run_script("options_theme_script.txt", ["wait 1200", "menu 2 4", "wait 60",
                                                    "screenshot build/options_theme.bmp", "quit"])
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        self.assertEqual(pixel_at(shot, 30, 60), 0xF0F0F0, "dialog background is not the desktop face colour")
        self.assertEqual(pixel_at(shot, 240, 342), 0xE1E1E1, "push-button face is not the desktop button colour")
        self.assertEqual(pixel_at(shot, 480, 292), 0xE1E1E1, "pop-up button face is not the desktop button colour")

    def test_game_opens_no_console_window(self):
        with open(EXE, "rb") as f:
            pe = f.read(4096)
        header = struct.unpack_from("<I", pe, 0x3C)[0]
        subsystem = struct.unpack_from("<H", pe, header + 0x5C)[0]
        self.assertEqual(subsystem, 2, "macrogue.exe is a console program (subsystem 3), not a Windows one (2)")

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
        r = run_script("save_script.txt", NEW_GAME + [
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

    def test_windowed_game_uses_native_windows_and_menu_bar(self):
        startup_dump = os.path.join(ROOT, "build", "startup_windows.txt")
        dump = os.path.join(ROOT, "build", "windows.txt")
        for path in (startup_dump, dump):
            if os.path.exists(path):
                os.remove(path)
        lines = ["wait 5", "dumpwindows build/startup_windows.txt"] + NEW_GAME + [
            "dumpwindows build/windows.txt", "quit"]
        r = run_script("native_script.txt", lines, headless=False, timeout=120)
        self.assertEqual(r.returncode, 0, r.stderr[-3000:])
        for path in (startup_dump, dump):
            for window in read_window_dump(path):
                if window["visible"] != "1":
                    continue
                left, top, _, _ = (int(v) for v in window["rect"].split(","))
                work_left, work_top, _, work_bottom = (int(v) for v in window["work"].split(","))
                self.assertGreaterEqual(left, work_left, f"{window['title']} frame extends left of the desktop")
                self.assertGreaterEqual(top, work_top, f"{window['title']} frame extends above the desktop")
                if window["menu"]:
                    bar_top, bar_bottom = (int(v) for v in window["bar"].split(","))
                    self.assertGreater(bar_bottom, bar_top, f"{window['title']} menu bar has no height")
                    self.assertGreaterEqual(bar_top, work_top, f"{window['title']} menu bar is off screen")
                    self.assertLessEqual(bar_bottom, work_bottom, f"{window['title']} menu bar is off screen")
        shown = {w["title"]: w for w in read_window_dump(dump) if w["visible"] == "1"}
        game = shown["Mac Rogue"]
        self.assertEqual(game.get("backend"), "sdl2")
        self.assertEqual(game["menu"].replace("&", ""), "File,Commands,Objects,Help")
        self.assertEqual((game["owner"], game["caption"], game["sizable"]), ("", "1", "1"))
        for panel in ("Status", "Message Window", "Moves"):
            self.assertEqual((shown[panel]["owner"], shown[panel]["menu"]), ("Mac Rogue", ""), panel)
        for window in shown.values():
            macw, mach = (int(v) for v in window["mac"].split("x"))
            self.assertEqual(window["client"], f"{macw * 2}x{mach * 2}", window["title"])


if __name__ == "__main__":
    unittest.main()
