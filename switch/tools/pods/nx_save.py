"""Restore an offline Switch save using SQLite's own rollback journal."""
from contextlib import closing
from pathlib import Path
import sqlite3


def install_restore(config, service, database_uri, t):
    def swap(selected):
        # Only Native.pause hands us the live file. The Go server has closed
        # its connections and RequireIdle has switched it to DELETE mode.
        target = config.GAME_DB_PATH
        if target != config.DATA_DIR / "game.db":
            raise ValueError(t("pods.runtime.save_in_use"))
        wal = Path(str(target) + "-wal")
        if wal.exists() and wal.stat().st_size:
            raise ValueError(t("pods.runtime.save_in_use"))

        def progress(status, remaining, total):
            if status in (sqlite3.SQLITE_BUSY, sqlite3.SQLITE_LOCKED):
                raise ValueError(t("pods.runtime.save_in_use"))

        with closing(sqlite3.connect(database_uri(selected, "mode=ro"), uri=True)) as source:
            if source.execute("PRAGMA integrity_check").fetchone() != ("ok",):
                raise ValueError(t("pods.runtime.backup_damaged"))
            if not source.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='users'").fetchone():
                raise ValueError(t("pods.runtime.not_a_backup"))
            # The embedded SQLite omits WAL. A backup into the paused file
            # commits as one transaction without a checkpoint or SD rename.
            with closing(sqlite3.connect(target, timeout=0)) as current:
                if current.execute("PRAGMA journal_mode").fetchone() != ("delete",):
                    raise ValueError(t("pods.runtime.save_in_use"))
                current.execute("PRAGMA synchronous=FULL")
                source.backup(current, progress=progress, sleep=0)

    service._swap_database = swap
