"""Source selection must distinguish revisions with the same release number."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "build"))
import native_release


class BunkerPin(unittest.TestCase):
    def test_rewind_protocol_is_generated_on_clean_and_partial_builds(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            bunker = work / "checkout"
            server = bunker / "server"
            (server / "mobile").mkdir(parents=True)
            manifest = server / "Makefile"
            original = "PROTO_USED = proto/gacha.proto\n"
            manifest.write_text(original + "PROTO_USED += proto/bunker_rewind.proto\n")
            generated = server / "gen/proto"
            generated.mkdir(parents=True)
            args = SimpleNamespace(bunker=None, no_download=True)
            with patch.object(native_release.shutil, "which", side_effect=lambda tool: tool), patch.object(native_release, "run") as run:
                native_release.archive_server_source(args, bunker, work, "go")
                self.assertEqual(run.call_args.args[:5], (
                    "protoc", "-I", ".", "proto/gacha.proto", "proto/bunker_rewind.proto"))
                for name in ("gacha.pb.go", "gacha_grpc.pb.go", "bunker_rewind.pb.go"):
                    (generated / name).touch()
                run.reset_mock()
                native_release.archive_server_source(args, bunker, work, "go")
                run.assert_called_once()
                (generated / "bunker_rewind_grpc.pb.go").touch()
                self.assertTrue(native_release.server_protos_ready(server))
                manifest.write_text(original)
                self.assertEqual(native_release.server_protos(server), ["proto/gacha.proto"])

    def test_offline_sibling_and_changed_commit(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, {}, clear=False):
            os.environ.pop("BUNKER_CHECKOUT", None)
            root, bunker, cache = (Path(tmp) / p for p in ("player", "bunker", "work"))
            root.mkdir()
            bunker.mkdir()

            def git(*args):
                return subprocess.check_output(
                    ["git", "-c", "user.name=Test", "-c", "user.email=test@example.org", *args],
                    cwd=bunker, text=True).strip()

            git("init", "-q")
            (bunker / "VERSION").write_text("1.0")
            git("add", "VERSION")
            git("commit", "-qm", "first")
            pin = {"release": "v1.0", "commit": git("rev-parse", "HEAD")}
            (root / "bunker.lock.json").write_text(json.dumps({"bunker": pin}))
            with patch.object(native_release, "ROOT", root):
                self.assertEqual(native_release.pinned_bunker(cache, offline=True), bunker)
                git("commit", "--allow-empty", "-qm", "second")
                with self.assertRaisesRegex(ValueError, "matching prepared"):
                    native_release.pinned_bunker(cache, offline=True)
                with self.assertRaisesRegex(ValueError, "pinned commit"):
                    native_release.pinned_bunker(cache, bunker, offline=True)
                os.environ["BUNKER_CHECKOUT"] = str(bunker)
                with self.assertRaisesRegex(ValueError, "pinned commit"):
                    native_release.pinned_bunker(cache, offline=True)
