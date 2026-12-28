"""Use real SQLite files to check the paused Switch restore path."""
import sqlite3
import tempfile
import unittest
from contextlib import closing
from pathlib import Path
from types import SimpleNamespace
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pods.nx_save import install_restore
from pods.pack import switch_restore_hook


def create(path, table, value):
    with closing(sqlite3.connect(path)) as db:
        db.execute(f"CREATE TABLE {table}(id INTEGER)")
        db.execute(f"INSERT INTO {table} VALUES(?)", (value,))
        db.commit()


class SwitchRestoreTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.target = self.root / "game.db"
        self.selected = self.root / "selected backup.db"
        create(self.target, "users", 1)
        create(self.selected, "users", 2)
        self.config = SimpleNamespace(DATA_DIR=self.root, GAME_DB_PATH=self.target)
        self.service = SimpleNamespace()
        install_restore(self.config, self.service, lambda f, opt: f.as_uri() + "?" + opt, str)

    def check_user(self, user):
        with closing(sqlite3.connect(self.target)) as db:
            self.assertEqual(db.execute("PRAGMA integrity_check").fetchall(), [("ok",)])
            self.assertEqual(db.execute("SELECT id FROM users").fetchall(), [(user,)])

    def test_restores_in_place_without_wal_or_a_file_swap(self):
        identity = self.target.stat().st_ino
        self.service._swap_database(self.selected)
        self.check_user(2)
        self.assertEqual(self.target.stat().st_ino, identity)
        self.assertEqual(self.target.read_bytes()[18:20], b"\x01\x01")

    def test_rejects_invalid_sources_before_writing(self):
        wrong = self.root / "other.db"
        create(wrong, "items", 3)
        with self.assertRaisesRegex(ValueError, "not_a_backup"):
            self.service._swap_database(wrong)
        wrong.write_bytes(b"not a database" * 128)
        with self.assertRaises(sqlite3.DatabaseError):
            self.service._swap_database(wrong)
        self.check_user(1)

    def test_requires_paused_save_and_no_pending_wal(self):
        self.config.GAME_DB_PATH = self.root / "pods-read.db"
        with self.assertRaisesRegex(ValueError, "save_in_use"):
            self.service._swap_database(self.selected)
        self.assertFalse(self.config.GAME_DB_PATH.exists())
        self.config.GAME_DB_PATH = self.target
        sidecar = self.root / "game.db-wal"
        sidecar.write_bytes(b"pending")
        with self.assertRaisesRegex(ValueError, "save_in_use"):
            self.service._swap_database(self.selected)
        self.assertEqual(sidecar.read_bytes(), b"pending")
        sidecar.unlink()
        self.check_user(1)

    def test_locked_save_stays_unchanged(self):
        with closing(sqlite3.connect(self.target)) as lock:
            lock.execute("BEGIN IMMEDIATE")
            with self.assertRaisesRegex(ValueError, "save_in_use"):
                self.service._swap_database(self.selected)
        self.check_user(1)

    def test_packaging_changes_only_the_final_swap(self):
        original = b'            backup("pre-restore")\n            swap(selected)\n'
        routed = b'            backup("pre-restore")\n            backup_service._swap_database(selected)\n'
        self.assertEqual(switch_restore_hook(original), routed)
        self.assertEqual(switch_restore_hook(routed), routed)
        for changed in (b"", original + routed, original * 2):
            with self.assertRaises(RuntimeError):
                switch_restore_hook(changed)
