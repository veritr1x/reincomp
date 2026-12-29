"""Check both editions' story readers and the device setting used by each player."""
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[3]
CXX = os.environ.get("CXX", "g++")


class LibraryStories(unittest.TestCase):
    @unittest.skipUnless(shutil.which(CXX), "requires a C++17 compiler")
    def test_only_library_calls_are_unlocked(self):
        with TemporaryDirectory() as temp:
            for region in ("global", "jp"):
                with self.subTest(region=region):
                    exe = Path(temp) / (region + (".exe" if os.name == "nt" else ""))
                    flags = ["-DREINCOMP_JP"] if region == "jp" else []
                    if os.name == "nt":
                        flags.append("-static")
                    subprocess.run([CXX, "-std=c++17", "-DADDRESS_SIZE_BITS=64", *flags,
                                    "-I" + str(ROOT / "third_party/remill-include"),
                                    Path(__file__).with_name("library-stories.cpp"), "-o", exe], check=True)
                    subprocess.run([exe], cwd=temp, check=True,
                                   env={**os.environ, "REINCOMP_PLAYER_DATA": temp, "REINCOMP_LOCAL_STORIES": "1"})
