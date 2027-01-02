"""The program that has the graphics driver build the game's shaders before a start (shader-build.h).

    python test_shader_build.py --compiler g++

On Linux with a display it also runs the player's own program (shader-builder.cpp).
"""
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import threading
import unittest

HERE = Path(__file__).resolve().parent
LINUX = sys.platform == "linux"
COMPILER = None


def library(rows):
    """The file of shader_library.py for programs given as (vertex, fragment, attribute names)."""
    texts = {}
    places = [texts.setdefault(text.encode(), len(texts)) for row in rows for text in row]
    numbers = [len(texts), len(rows), *map(len, texts), *places]
    return b"RESHADE1" + struct.pack(f"<{len(numbers)}I", *numbers) + b"".join(texts)


class ShaderBuild(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.folder = Path(folder.name)
        cls.program = cls.compile(HERE/"shader-build.cpp", *([] if LINUX else ["-static"]))

    @classmethod
    def compile(cls, source, *options):
        out = cls.folder/(source.stem + ".exe")
        subprocess.run([COMPILER, "-std=c++17", "-O2", "-Wall", "-Wextra", source, "-o", out, "-pthread", *options], check=True)
        return out

    def start(self, data, *missing, command=None):
        (self.folder/"library").write_bytes(data)
        child = subprocess.Popen(command or [self.program, self.folder/"library", self.folder/"calls", *missing],
                                 text=True, bufsize=1, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                 env={**os.environ, "REINCOMP_BUILD_SHADERS": str(self.folder/"library")})
        # A program that hangs ends the test instead of holding it up.
        guard = threading.Timer(30, child.kill)
        guard.start()
        for done in (guard.cancel, child.stderr.close, child.stdout.close, child.stdin.close, child.wait, child.kill):
            self.addCleanup(done)
        return child

    def calls(self):
        return (self.folder/"calls").read_text().splitlines()

    def test_programs_reach_the_driver_as_the_engine_hands_them_over(self):
        rows = [(f"vertex{n}", f"fragment{n % 7}", "in_POSITION0 in_TEXCOORD0" if n % 2 else "") for n in range(100)]
        rows[90] = ("refuse", "fragment0", "")
        child = self.start(library(rows))
        self.assertEqual(child.stdout.readline(), "driver Vendor | Card | 4.5\n")
        self.assertRegex(child.stdout.readline(), r"^sample \d+ 100\n$")
        sample = self.calls()
        self.assertEqual(sample[0], "threads ffffffff")
        self.assertEqual(sample[-1], "finish, 0 left")
        self.assertEqual(len(sample), 66)
        child.stdin.write("build 40\n")
        *_, last = child.stdout
        self.assertEqual(last, "done 1\n")
        # It ends by itself. Its input is still open here, as it is in the launcher.
        self.assertEqual(child.wait(10), 0)
        built = self.calls()[len(sample):]
        self.assertEqual(built.pop(), "finish, 0 left")
        self.assertEqual([line.rpartition(" waiting=")[0] for line in built],
                         [f"V:{vertex} F:{fragment} " + ("0=in_POSITION0 1=in_TEXCOORD0 " if names else "") + "hint"
                          for vertex, fragment, names in rows[40:]])
        self.assertLessEqual({int(line.rpartition("=")[2]) for line in built}, set(range(1, 9)))

    def test_battle_programs_are_drawn_as_the_game_draws_them(self):
        mesh = "in_POSITION0 in_NORMAL0 in_TANGENT0 in_COLOR0 in_TEXCOORD0 in_TEXCOORD1 in_TEXCOORD2 in_TEXCOORD3"
        effect = "in_POSITION0 in_COLOR0 in_TEXCOORD0 in_TEXCOORD1 in_TEXCOORD2"
        shadow = "in_POSITION0 in_TEXCOORD0 in_TEXCOORD2 in_TEXCOORD3"
        data = library([("first", "f", mesh), ("refuse", "f", mesh), ("post", "f", "in_POSITION0"),
                        ("last", "f", effect), ("caster", "SV_TARGET0", shadow)])
        child = self.start(data, "", "draw")
        self.assertEqual(child.stdout.readline(), "driver Vendor | Card | 4.5\n")
        child.stdin.write("build 1\n")
        self.assertEqual(child.stdout.readlines()[-1], "done 1\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        # Each draw records its enabled attributes, two strides and the type of the third attribute.
        # The timed sample and the build after it only link.
        self.assertEqual([line for line in self.calls() if not line.startswith(("V:", "threads"))],
                         ["mesh ff 40 40 half", "mesh f7 36 36 half",
                          "fullscreen depth", "fullscreen color", "effect 1f 76 76 float",
                          "shadow24 f 40 4 half", "shadow24 f 40 8 half", "shadow24 f 40 8 float",
                          "shadow24 f 40 12 half", "shadow24 f 40 40 half", "shadow24 f 36 36 half"]
                         + ["finish, 0 left"] * 3)

    def test_normal_input_is_shared_by_shadow_and_color_passes(self):
        names = "in_POSITION0 in_NORMAL0 in_COLOR0 in_TEXCOORD0 in_TEXCOORD2 in_TEXCOORD3"
        data = library([("v", "SV_TARGET0", names), ("v", "SV_Target0", names)])
        child = self.start(data, "", "draw")
        child.communicate()
        self.assertEqual(child.returncode, 0)
        draws = [line for line in self.calls() if line.startswith(("mesh", "shadow"))]
        self.assertEqual([line.split()[0] for line in draws], ["shadow16"] * 6 + ["mesh"] * 6)
        self.assertIn("shadow16 3f 40 40 byte", draws)
        self.assertIn("mesh 3f 40 40 byte", draws)

    def test_missing_draw_function_keeps_link_only_preparation(self):
        child = self.start(library([("first", "f", "in_POSITION0 in_TEXCOORD2")]), "glDrawArrays", "draw")
        self.assertEqual(child.stdout.readline(), "driver Vendor | Card | 4.5\n")
        child.stdin.write("build 0\n")
        self.assertEqual(child.stdout.readlines()[-1], "done 0\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        self.assertFalse(any(line.startswith("effect") for line in self.calls()))

    def test_programs_are_built_as_new_ones_and_kept(self):
        rows = [(f"#version 450\nvertex{n}", "#version 450\nfragment", "") for n in range(12)]
        rows[7] = ("#version 450\nrefuse", "#version 450\nfragment", "")
        child = self.start(library(rows), "", "store")
        # Progress of a version that only filled the driver's cache does not count.
        self.assertEqual(child.stdout.readline(), "driver Vendor | Card | 4.5 | complete programs 1\n")
        self.assertRegex(child.stdout.readline(), r"^sample \d+ 12\n$")
        sample = self.calls()
        child.stdin.write("build 6\n")
        self.assertEqual(child.stdout.readlines()[-1], "done 1\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        kept = lambda calls: [int(line.split()[1]) for line in calls if line.startswith("kept")]
        # The driver is not asked for the ones that are there, and one it refuses is not kept.
        self.assertEqual(kept(sample), [1, 2, 3, 4, 6, 8, 9, 11])
        self.assertEqual(kept(self.calls()[len(sample):]), [6, 8, 9, 11])
        text = (self.folder/"calls").read_text()
        self.assertIn("V:#version 450\nnew\nvertex1 F:#version 450\nnew\nfragment ", text)
        self.assertNotIn("450\nvertex", text)

    def test_battle_warmup_loads_new_and_saved_binaries_and_leaves_the_rest_alone(self):
        rows = [(f"v{i}", "f", "in_POSITION0") for i in range(128)]
        rows[2] = ("ui", "f", "in_POSITION0 in_COLOR0 in_TEXCOORD0")
        rows[3] = ("refuse", "f", "in_POSITION0")
        child = self.start(library(rows), "", "battle")
        child.stdout.readline()
        self.assertRegex(child.stdout.readline(), r"^sample \d+ 128 4\n$")
        sample = self.calls()
        self.assertFalse(any(s.startswith("fullscreen") for s in sample))
        child.stdin.write("build 0\n")
        lines = child.stdout.readlines()
        self.assertRegex(next(s for s in lines if s.startswith("draws ")),
                         r"^draws \d+ us each, 2 of 4 battle programs, 1 unsupported, 1 failed")
        self.assertEqual(lines[-1], "done 1\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        built = self.calls()[len(sample):]
        self.assertEqual(built[:4], ["loaded 0", "fullscreen depth", "fullscreen color", "finish, 1 left"])
        self.assertLess(built.index("kept 1"), built.index("loaded 1"))
        self.assertEqual(built[built.index("loaded 1") + 1], "fullscreen depth")
        self.assertEqual(built.count("fullscreen depth"), 2)
        self.assertEqual(built.count("fullscreen color"), 2)
        self.assertEqual(built.count("loaded 2"), 1)
        self.assertEqual(built.count("refuse F:new"), 1)
        self.assertIn("kept 127", built)
        self.assertEqual(built[-1], "finish, 0 left")

    def test_warmup_runs_on_a_complete_store_and_on_resume(self):
        rows = [(f"v{i}", "f", "in_POSITION0") for i in range(128)]
        for cursor in (128, 93):
            child = self.start(library(rows), "", "cached")
            child.stdout.readline()
            self.assertRegex(child.stdout.readline(), r"^sample \d+ 128 4 cached\n$")
            sample = self.calls()
            child.stdin.write(f"build {cursor}\n")
            self.assertEqual(child.stdout.readlines()[-1], "done 0\n")
            self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
            built = self.calls()[len(sample):]
            self.assertEqual([s for s in built if s.startswith("loaded")],
                             [f"loaded {i}" for i in [*range(4), *range(cursor, 128)]])
            self.assertEqual(built.count("finish, 1 left"), 4)
            self.assertEqual(built.count("fullscreen depth"), 4)
            self.assertEqual(built[-1], "finish, 0 left")

    def test_skipping_warmup_preserves_the_saved_build_cursor(self):
        child = self.start(library([(f"v{i}", "f", "in_POSITION0") for i in range(100)]), "", "skip")
        child.stdout.readline()
        self.assertRegex(child.stdout.readline(), r"^sample \d+ 100 30 cached\n$")
        child.stdin.write("build 100\n")
        self.assertTrue(child.stdout.readline().startswith("warming "))
        child.stdin.close()
        self.assertEqual(child.stdout.readlines()[-1], "built 100\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        self.assertLess(self.calls().count("fullscreen depth"), 30)
        self.assertEqual(self.calls()[-1], "finish, 0 left")

    def test_unavailable_draws_still_allow_the_normal_build(self):
        child = self.start(library([("v", "f", "in_POSITION0")] * 128), "glDrawArrays", "battle")
        child.stdout.readline()
        self.assertRegex(child.stdout.readline(), r"^sample \d+ 128\n$")
        child.stdin.write("build 0\n")
        self.assertEqual(child.stdout.readlines()[-1], "done 0\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        self.assertIn("kept 127", self.calls())
        self.assertNotIn("fullscreen depth", self.calls())

    def test_a_card_that_loads_slowly_gets_every_program_from_its_source_and_drawn(self):
        rows = [(f"v{i}", "f", "in_POSITION0") for i in range(100)]
        rows[7], rows[70] = ("refuse", "f", "in_POSITION0"), ("ui", "f", "in_POSITION0 in_COLOR0 in_TEXCOORD0")
        child = self.start(library(rows), "", "source")
        # Progress of a version that kept the programs, or drew none, does not count.
        self.assertEqual(child.stdout.readline(), "driver Vendor | Card | 4.5 | first draw 4\n")
        self.assertRegex(child.stdout.readline(), r"^sample \d+ 100\n$")
        sample = self.calls()
        # The driver is waited for before it holds the draws of many programs.
        self.assertEqual([line for line in sample if line.startswith("finish")], ["finish, 0 left"] * 5)
        child.stdin.write("build 30\n")
        self.assertEqual(child.stdout.readlines()[-1], "done 0\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        built = self.calls()[len(sample):]
        self.assertEqual([line.split()[0] for line in built if line.startswith("V:")], [f"V:{row[0]}" for row in rows[30:]])
        self.assertEqual(built.count("fullscreen depth"), 69)
        self.assertEqual(built.count("fullscreen color"), 69)
        self.assertEqual([line for line in built if line.startswith("finish")], ["finish, 0 left"] * 6)
        self.assertFalse(any(line.startswith(("kept", "loaded")) for line in self.calls()))

    def test_without_draws_a_card_that_loads_slowly_still_gets_every_program(self):
        child = self.start(library([("v", "f", "in_POSITION0")] * 40), "glDrawArrays", "source")
        child.stdout.readline(), child.stdout.readline()
        child.stdin.write("build 0\n")
        self.assertEqual(child.stdout.readlines()[-1], "done 0\n")
        self.assertEqual((child.wait(10), child.stderr.read()), (0, ""))
        self.assertFalse(any(line.startswith("fullscreen") for line in self.calls()))

    def test_it_stops_when_its_input_closes(self):
        child = self.start(library([(f"slow{n}", "fragment", "") for n in range(2000)]))
        child.stdout.readline(), child.stdout.readline()
        child.stdin.write("build 0\n")
        first = child.stdout.readline()
        child.stdin.close()
        *_, last = child.stdout
        self.assertEqual(child.wait(10), 0)
        first, last = (int(line.removeprefix("built ")) for line in (first, last))
        self.assertLess(first, last)
        self.assertLess(last, 100)
        self.assertEqual(len([line for line in self.calls() if line.startswith("V:")]), 64 + last)

    def test_only_the_check_when_nothing_is_to_be_built(self):
        child = self.start(library([("vertex", "fragment", "")]))
        said, errors = child.communicate()
        self.assertRegex(said, r"^driver .*\nsample \d+ 1\n$")
        self.assertEqual((child.returncode, errors, len(self.calls())), (0, "", 3))

    def test_a_damaged_file_or_an_old_driver_is_refused(self):
        whole = library([("vertex", "fragment", "in_POSITION0")])
        self.assertEqual(whole[12:16], struct.pack("<I", 1))
        for damaged in (b"", whole[:-1], whole + b"x", whole[:20], b"x" + whole[1:], library([]),
                        whole[:28] + struct.pack("<I", 3) + whole[32:]):
            child = self.start(damaged)
            said, errors = child.communicate()
            self.assertEqual((child.returncode, said), (2, ""), damaged[:32])
            self.assertIn("missing or damaged", errors)
        child = self.start(whole, "glLinkProgram")
        said, errors = child.communicate()
        self.assertEqual((child.returncode, said), (3, ""))
        self.assertIn("lacks a function", errors)
        # Not every driver can be told how many threads to use.
        child = self.start(whole, "glMaxShaderCompilerThreadsARB")
        child.communicate()
        self.assertEqual((child.returncode, self.calls()[-1]), (0, "finish, 0 left"))

    @unittest.skipUnless(LINUX and os.environ.get("DISPLAY"), "needs Linux with a display")
    def test_the_linux_program_builds_with_a_real_driver(self):
        builder = self.compile(HERE.parents[1]/"linux/shader-builder.cpp", "-lGL", "-lX11")
        vertex = "#version 450\nin vec4 in_POSITION0;\nvoid main(){gl_Position = in_POSITION0;}\n"
        fragment = "#version 450\nlayout(location = 0) out vec4 color;\nvoid main(){color = vec4(%d);}\n"
        rows = [(vertex, fragment % n, "in_POSITION0") for n in range(20)] + [(vertex, "damaged", "in_POSITION0")]
        child = self.start(library(rows), command=[builder])
        self.assertRegex(child.stdout.readline(), r"^driver .+ \| .+ \| 4\.\d")
        self.assertRegex(child.stdout.readline(), r"^sample \d+ 21\n$")
        child.stdin.write("build 0\n")
        *_, last = child.stdout
        self.assertEqual(last, "done 1\n")
        self.assertEqual(child.wait(10), 0)


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] != "--compiler":
        raise SystemExit(__doc__)
    COMPILER = sys.argv[2]
    unittest.main(argv=sys.argv[:1])
