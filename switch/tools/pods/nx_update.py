"""Update the player on the console.

A release publishes an empty player for each edition, without game files. The
installed NRO still holds the game and the original master data its owner chose
in the web builder. Download the new empty player, apply its own master data
patch to that original and pack the same files again. The result matches what
the web builder makes from the same inputs (Bunker's web/switch-nro.mjs).

Nothing is replaced here. The finished NRO is written beside the installed one
and read back. source/server/nx_update.c asks the player, shows the progress and
swaps the two files on the next start, before the package is opened.
"""
from __future__ import annotations

import contextlib
import hashlib
import http.client
import importlib.util
import io
import json
import marshal
import os
import re
import struct
import sys
import threading
import time
import types
import urllib.error
import urllib.request
import zipfile
import zlib
from dataclasses import dataclass
from pathlib import Path

LATEST = "https://api.github.com/repos/veritr1x/reincomp/releases/latest"
SOURCE = "https://raw.githubusercontent.com/veritr1x/reincomp/v{version}/{name}"
TEMPLATE = ("https://github.com/veritr1x/reincomp/releases/download/v{version}/"
            "reincomp-switch-{region}-template-{version}.nro.bin")
NOTICES = "https://github.com/veritr1x/bunker/releases/download/v{version}/bunker-notices-{prefix}.zip"
BUILDER = "Use the web builder for this update."
# A console that has never been online can have a clock that predates the certificates.
OFFLINE = "Could not check for updates. Check the internet connection and the console's date."
VERSION = re.compile(r"(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})")
DIGEST = re.compile("[0-9a-f]{64}")
SLOT = b"BUNKER_NX_INPUT/"
BLOCK = 256 * 1024
TEMPLATE_LIMIT = 256 * 1024 * 1024
NOTICE_LIMIT = 256 * 1024 * 1024
TIMEOUT = 5
ATTEMPTS = 5
CACHE_SECONDS = 600

# Keep these in step with nx_update.h.
NONE, CHECKING, OFFER, WORKING, READY, FAILED = range(6)
WAITING, INSTALL, LATER, SKIP = range(4)


class UpdateError(Exception):
    """A reason the player can act on. It is shown on the console as it is."""


class Cancelled(Exception):
    pass


def newer(version: str, current: str) -> bool:
    a, b = VERSION.fullmatch(version), VERSION.fullmatch(current)
    return bool(a and b) and tuple(map(int, a.groups())) > tuple(map(int, b.groups()))


@dataclass(frozen=True)
class Release:
    version: str
    # Absent when the release has no console player for this edition.
    url: str = ""
    size: int = 0
    sha256: str = ""
    master: str = ""
    tables: str = ""

    @property
    def installable(self) -> bool:
        return bool(self.url)


class SecureRedirects(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not newurl.startswith("https://"):
            raise urllib.error.URLError("Insecure redirect")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


class Web:
    """HTTPS with the packaged certificates. The console has no store OpenSSL can read."""

    def __init__(self, certificates: Path):
        self.certificates = certificates
        self.opener = None
        self.lock = threading.Lock()

    def open(self, url, start=0):
        with self.lock:
            if self.opener is None:
                import ssl

                context = ssl.create_default_context(cadata=self.certificates.read_text(encoding="ascii"))
                self.opener = urllib.request.build_opener(
                    urllib.request.ProxyHandler({}), urllib.request.HTTPSHandler(context=context), SecureRedirects())
        headers = {"User-Agent": "reincomp-switch", "Accept-Encoding": "identity"}
        if start:
            headers["Range"] = f"bytes={start}-"
        return self.opener.open(urllib.request.Request(url, headers=headers), timeout=TIMEOUT)

    def json(self, url):
        with self.open(url) as reply:
            data = reply.read((1 << 20) + 1)
        if len(data) > 1 << 20:
            raise ValueError("Unexpected release information")
        return json.loads(data)


def latest_release(web, current: str, region: str) -> Release:
    """One request when up to date. The pins come from the release's own tag."""
    tag = web.json(LATEST)["tag_name"]
    version = tag.removeprefix("v")
    if tag == version or not VERSION.fullmatch(version):
        raise ValueError("Unexpected release name")
    if not newer(version, current):
        return Release(version)
    lock = web.json(SOURCE.format(version=version, name="release.lock.json"))
    pin = (lock.get("jp", {}) if region == "jp" else lock).get("switchRelease", {})
    profile = web.json(SOURCE.format(version=version, name="game/regions.json")).get(region, {})
    digests = pin.get("sha256"), profile.get("patchedMasterSHA256"), profile.get("masterTablesSHA256")
    size = pin.get("size")
    if (pin.get("region") != region or pin.get("format") != 3 or type(size) is not int
            or not 4096 <= size <= TEMPLATE_LIMIT
            or not all(isinstance(d, str) and DIGEST.fullmatch(d) for d in digests)):
        return Release(version)
    return Release(version, TEMPLATE.format(version=version, region=region), size, *digests)


def align(value: int, multiple: int) -> int:
    return -(-value // multiple) * multiple


class Slice(io.RawIOBase):
    """A file inside the player, for zipfile."""

    def __init__(self, stream, start, size):
        self.stream, self.start, self.size, self.at = stream, start, size, 0

    def readable(self):
        return True

    def seekable(self):
        return True

    def seek(self, offset, whence=0):
        self.at = max(0, offset + (0, self.at, self.size)[whence])
        return self.at

    def readinto(self, buffer):
        count = max(0, min(len(buffer), self.size - self.at))
        self.stream.seek(self.start + self.at)
        data = self.stream.read(count)
        buffer[:len(data)] = data
        self.at += len(data)
        return len(data)


class Template:
    """An empty player: program code, icon and title, then a RomFS with input slots."""

    def __init__(self, stream, size):
        self.stream, self.size = stream, size
        head = self.read(0, 32)
        if head[16:20] != b"NRO0":
            raise UpdateError("The downloaded player is invalid. " + BUILDER)
        self.code = struct.unpack_from("<I", head, 24)[0]
        magic, version, *parts = struct.unpack("<4sI6Q", self.read(self.code, 56))
        self.parts = parts
        self.romfs = self.code + parts[4]
        self.header = list(struct.unpack("<10Q", self.read(self.romfs, 80)))
        h = self.header
        if (magic != b"ASET" or version or self.romfs + parts[5] != size or h[0] != 80 or h[9] != 512
                or h[7] + h[8] != parts[5] or h[8] > 8 << 20
                or any(h[i] + h[i + 1] != h[i + 2] for i in (1, 3, 5))):
            raise UpdateError("The downloaded player is invalid. " + BUILDER)
        self.table = bytearray(self.read(self.romfs + h[7], h[8]))
        # name: (position in the table, absolute position, size), only for the root folder
        self.files, self.order = {}, []
        at = 0
        while at < len(self.table):
            parent, _, start, length, _, count = struct.unpack_from("<IIQQII", self.table, at)
            if parent == 0:
                name = self.table[at + 32:at + 32 + count].decode()
                self.files[name] = at, self.romfs + h[9] + start, length
                self.order.append(name)
            at += 32 + align(count, 4)

    def read(self, at, count):
        self.stream.seek(at)
        data = self.stream.read(count)
        if len(data) != count:
            raise UpdateError("The downloaded player is incomplete. Try again.")
        return data

    def file(self, name):
        _, at, size = self.files[name]
        return self.read(at, size)

    def slots(self):
        """Input slots in table order, the order in which the web builder adds the files."""
        found = []
        for name in self.order:
            _, _, size = self.files[name]
            if size == len(SLOT) + len(name.encode()) + 1 and self.file(name) == SLOT + name.encode() + b"\n":
                found.append(name)
            elif size < 256 and self.file(name).startswith(SLOT):
                raise UpdateError("The downloaded player is invalid. " + BUILDER)
        return found

    def notice_pack(self):
        """Only trust the Bunker version and pack pin inside the verified template."""
        if "notices.zip" not in self.files and "notice-pack.json" not in self.files:
            return None
        try:
            if ("notices.zip" not in self.slots() or self.files["notice-pack.json"][2] > 256
                    or self.files["bunker.txt"][2] > 32):
                raise ValueError
            version = self.file("bunker.txt").decode("ascii")
            pin = json.loads(self.file("notice-pack.json"))
            size, sha = pin["size"], pin["sha256"]
            if (not VERSION.fullmatch(version) or type(size) is not int or not 0 < size <= NOTICE_LIMIT
                    or not DIGEST.fullmatch(sha)):
                raise ValueError
        except (ValueError, KeyError, TypeError) as exc:
            raise UpdateError("Invalid notice pack information. " + BUILDER) from exc
        return NOTICES.format(version=version, prefix=sha[:12]), size, sha

    def check(self, marker: str, apk: str):
        """This edition's console player, which accepts the game file already installed."""
        wanted = {marker.encode() + b"\0", apk.encode()}
        tail, at = b"", 0
        while at < self.code and wanted:
            data = self.read(at, min(4 << 20, self.code - at))
            wanted = {text for text in wanted if text not in tail + data}
            tail = data[-256:]
            at += len(data)
        if wanted:
            raise UpdateError("This release needs a new copy of the game. " + BUILDER)

    def patcher(self):
        """The release's own master data patch.

        The digest pinned by the release has been checked before this runs. Its
        modules are compiled code, so the Python version has to match as well.
        """
        _, at, size = self.files["stdlib.zip"]
        with zipfile.ZipFile(io.BufferedReader(Slice(self.stream, at, size))) as library:
            name = next(n for n in library.namelist() if n.endswith(".pyc"))
            with library.open(name) as module:
                magic = module.read(4)
        if magic != importlib.util.MAGIC_NUMBER:
            raise UpdateError("This release uses a newer runtime. " + BUILDER)
        source, code = marshal.loads(self.file("packages.bin"))["patcher.patch_masterdata"]
        module = types.ModuleType("nx_release_patcher")
        module.__file__ = source
        exec(marshal.loads(zlib.decompress(code)), module.__dict__)
        return module


def patch_master(module, original: Path, output: Path) -> bytes:
    """Run the patch the way the web builder does, without its console output."""
    log = io.StringIO()
    argv, previous = sys.argv, sys.modules.get(module.__name__)
    sys.argv = ["patch_masterdata.py", "--input", str(original), "--output", str(output)]
    sys.modules[module.__name__] = module
    try:
        with contextlib.redirect_stdout(log), contextlib.redirect_stderr(log):
            try:
                module.main()
            except SystemExit as stop:
                if stop.code:
                    raise UpdateError("The master data patch failed. " + BUILDER) from stop
        return output.read_bytes()
    finally:
        sys.argv = argv
        if previous is None:
            sys.modules.pop(module.__name__, None)
        else:
            sys.modules[module.__name__] = previous
        output.unlink(missing_ok=True)


def check_master(data: bytes, release: Release):
    if hashlib.sha256(data).hexdigest() == release.master:
        return
    # LZ4 may pack the same tables differently. Compare their contents.
    from patcher.master_digest import table_digest

    if table_digest(data) != release.tables:
        raise UpdateError("The patched master data differs from the release. " + BUILDER)


def save(out, data):
    try:
        out.write(data)
    except OSError as error:
        raise UpdateError("Could not write to the SD card. Check its free space.") from error


def copy(source, size, write, step, digest=None):
    while size:
        step(0)
        data = source.read(min(BLOCK * 4, size))
        if not data:
            raise UpdateError("A file ended early. Check the SD card.")
        if digest is not None:
            digest.update(data)
        write(data)
        size -= len(data)
        step(len(data))


def assemble(template: Template, inputs: dict, output: Path, step) -> tuple[int, int]:
    """Write the template with its slots filled. Returns the size and CRC-32.

    INPUTS maps each slot to (open file, size, expected SHA-256 or None).
    Byte for byte the layout of fillInputs in Bunker's web/switch-nro.mjs.
    """
    slots = template.slots()
    if set(slots) != set(inputs):
        raise UpdateError("This release needs other game files. " + BUILDER)
    h, table = list(template.header), bytearray(template.table)
    data_end = template.romfs + h[1]
    cursor = h[1] - h[9]
    layout = []
    for name in slots:
        source, size, sha = inputs[name]
        offset = align(cursor, 16)
        struct.pack_into("<QQ", table, template.files[name][0] + 8, offset, size)
        layout.append((offset - cursor, source, size, sha))
        cursor = offset + size
    padding = align(cursor, 4) - cursor
    delta = h[9] + cursor + padding - h[1]
    for i in (1, 3, 5, 7):
        h[i] += delta
    assets = list(template.parts)
    assets[4] = align(template.romfs, 16) - template.code
    assets[5] = h[7] + h[8]
    written, crc = 0, 0

    with output.open("wb") as out:
        def write(data):
            nonlocal written, crc
            save(out, data)
            written += len(data)
            crc = zlib.crc32(data, crc)

        def section(start, end):
            template.stream.seek(start)
            copy(template.stream, end - start, write, step)

        section(0, template.code)
        write(struct.pack("<4sI6Q", b"ASET", 0, *assets))
        section(template.code + 56, template.romfs)
        write(bytes(align(template.romfs, 16) - template.romfs))
        write(struct.pack("<10Q", *h))
        section(template.romfs + 80, data_end)
        for gap, source, size, sha in layout:
            write(bytes(gap))
            digest = hashlib.sha256() if sha else None
            copy(source, size, write, step, digest)
            if digest and digest.hexdigest() != sha:
                raise UpdateError("The installed NRO is damaged. " + BUILDER)
        write(bytes(padding))
        section(data_end, template.romfs + template.header[7])
        write(table)
        out.flush()
        os.fsync(out.fileno())
    return written, crc


def file_crc(path: Path, step) -> int:
    crc = 0

    def add(data):
        nonlocal crc
        crc = zlib.crc32(data, crc)

    with path.open("rb", buffering=0) as stream:
        copy(stream, path.stat().st_size, add, step)
    return crc


class Updates:
    """The check at startup, the player's answer and the installation."""

    def __init__(self, bridge, rom: Path, preferences, *, web=None, log=None):
        self.bridge, self.rom, self.preferences = bridge, rom, preferences
        self.region = (rom / "region.txt").read_text(encoding="ascii").strip()
        self.current = (rom / "player.txt").read_text(encoding="utf-8").strip()
        # No package: an emulator build, or a start from the kept previous version.
        package = bridge.package()
        self.enabled = package is not None
        if self.enabled:
            program, self.marker, self.apk, self.original = package
            self.program = Path(program)
        self.web = web or Web(rom / "cacert.pem")
        self.log = log or (lambda text: None)
        self.lock = threading.Lock()
        self.found, self.checked = None, 0.0
        self.closing = threading.Event()
        # Set once the local services run. The console shows the progress from then on.
        self.services = threading.Event()
        self.thread = None

    def beside(self, suffix):
        return self.program.with_name(self.program.name + suffix)

    # The launcher page

    def release(self) -> Release:
        """The newest release. The page asks each time it opens, so keep the answer for a while."""
        with self.lock:
            if self.found is None or time.monotonic() - self.checked > CACHE_SECONDS:
                self.found = latest_release(self.web, self.current, self.region)
                self.checked = time.monotonic()
            return self.found

    def describe(self) -> dict:
        try:
            release = self.release()
        except (OSError, ValueError, KeyError, TypeError, AttributeError, http.client.HTTPException) as error:
            self.log(f"update check failed: {type(error).__name__}")
            raise OSError(OFFLINE) from error
        return {"version": release.version, "current": self.current,
                "available": newer(release.version, self.current), "portable": release.installable}

    def install_next(self):
        """Install once the game has closed: the next start does it without asking again."""
        release = self.release()
        if not release.installable:
            raise ValueError(BUILDER)
        self.preferences.change({"install": release.version})
        self.bridge.restart_game()

    # Startup

    def start(self):
        if not self.enabled:
            self.bridge.update(NONE, "", 0)
            return
        self.thread = threading.Thread(target=self.run, name="bunker-update", daemon=True)
        self.thread.start()

    def close(self):
        """The process can only end once its threads have."""
        self.closing.set()
        if self.thread is not None:
            self.thread.join(2)

    def run(self):
        state, message = NONE, ""
        try:
            release = self.choose()
            if release is not None:
                # A download during startup made the services take several times as long.
                self.bridge.update(WORKING, "Preparing the update...", -1)
                while not self.services.wait(0.1):
                    if self.stopped():
                        raise Cancelled
                self.install(release)
                state = READY
        except Cancelled:
            pass
        except UpdateError as error:
            state, message = FAILED, str(error)
        except Exception as error:  # a fault here must never keep the game from starting
            self.log(f"update failed: {type(error).__name__}: {error}")
            state, message = FAILED, "The update could not be installed."
        if state != READY:
            self.discard()
        if not self.closing.is_set():
            self.bridge.update(state, message, 0)

    def choose(self) -> Release | None:
        """The release to install now, after asking unless the player already has."""
        self.discard()
        if self.beside(".new").exists():
            # nx_update_swap could not rename the files. Do not download the same update again.
            name = self.program.name
            raise UpdateError("The update is ready but could not be put in place. "
                              f"Close Bunker and replace {name} with {name}.new.")
        requested = self.preferences["install"]
        if requested:
            # Once only. A failed installation must not repeat on every start.
            self.preferences.change({"install": ""})
        if not (requested or self.preferences["updates"]):
            return None
        try:
            if not self.bridge.online():
                raise OSError("offline")
            release = self.release()
        except Exception as error:  # offline, rate limited or not published yet
            self.log(f"update check failed: {type(error).__name__}")
            if requested:
                raise UpdateError(OFFLINE) from error
            return None
        self.log(f"installed {self.current}, latest {release.version}")
        if not release.installable or not newer(release.version, self.current):
            return None
        if release.version == requested:
            return release
        if release.version == self.preferences["skipped"]:
            return None
        if self.preferences["autoInstall"]:
            return release
        self.bridge.update(OFFER, release.version, 0)
        while True:
            choice = self.bridge.update_choice()
            if choice == INSTALL:
                return release
            if choice == SKIP:
                self.preferences.change({"skipped": release.version})
            if choice != WAITING or self.stopped():
                return None
            time.sleep(0.05)

    def stopped(self):
        return self.closing.is_set() or self.bridge.stopping()

    def progress(self, text, total):
        """Report at most once per percent, and stop as soon as the player asks."""
        done, shown = 0, None

        def step(count):
            nonlocal done, shown
            if self.stopped() or self.bridge.update_choice() == LATER:
                raise Cancelled
            done += count
            percent = min(100, done * 100 // total) if total else -1
            if percent != shown:
                shown = percent
                self.bridge.update(WORKING, text, percent)

        step(0)
        return step

    def discard(self):
        if not self.enabled:
            return
        for suffix in (".download", ".part", ".master", ".notices"):
            with contextlib.suppress(OSError):
                self.beside(suffix).unlink(missing_ok=True)

    def notices(self, template: Template, need: int, free: int):
        current = self.rom / "notices.zip"
        pin = template.notice_pack()
        if not pin:
            if current.is_file():
                raise UpdateError("The new player is missing its notice pack. " + BUILDER)
            return None
        url, size, sha = pin
        # The new NRO needs one copy. Only a changed pack needs staging space.
        if current.is_file() and current.stat().st_size == size and self.matches(
                current, size, sha, "Checking installed notices..."):
            source = current
        else:
            source = self.beside(".notices")
            need += size
        self.check_space(free, need + size)
        if source != current:
            self.download(url, size, sha, source, "Downloading notices...")
        return source, size, sha

    @staticmethod
    def check_space(free, need):
        if free < need:
            raise UpdateError(f"Free {(need - free) // (1 << 20) + 1} MB on the SD card, then try again.")

    def install(self, release: Release):
        game, original = self.rom / "base.apk", self.rom / "original-master.bin.e"
        # The download, the new NRO and the game files its first start unpacks.
        need = release.size * 2 + game.stat().st_size * 2 + (64 << 20)
        free = self.bridge.free_space()
        self.check_space(free, need)
        download, part = self.beside(".download"), self.beside(".part")
        self.download(release.url, release.size, release.sha256, download, f"Downloading re[in]comp {release.version}...")
        with download.open("rb") as stream:
            template = Template(stream, release.size)
            template.check(self.marker, self.apk)
            notices = self.notices(template, need, free)
            self.progress("Preparing the master data...", 0)
            master = patch_master(template.patcher(), original, self.beside(".master"))
            check_master(master, release)
            with game.open("rb") as apk, original.open("rb") as source, contextlib.ExitStack() as files:
                inputs = {
                    "base.apk": (apk, game.stat().st_size, self.apk),
                    "master.bin": (io.BytesIO(master), len(master), None),
                    "original-master.bin.e": (source, original.stat().st_size, self.original),
                    "region.txt": (io.BytesIO((self.region + "\n").encode()), len(self.region) + 1, None),
                }
                if notices:
                    path, length, sha = notices
                    inputs["notices.zip"] = (files.enter_context(path.open("rb")), length, sha)
                total = release.size + sum(item[1] for item in inputs.values())
                size, crc = assemble(template, inputs, part, self.progress("Building the new NRO...", total))
        download.unlink()
        self.beside(".notices").unlink(missing_ok=True)
        # Read everything back. A card that returns other data must not replace a working player.
        if part.stat().st_size != size or file_crc(part, self.progress("Checking the new NRO...", size)) != crc:
            raise UpdateError("The SD card returned different data. Check the card before you update.")
        self.beside(".new").unlink(missing_ok=True)
        os.rename(part, self.beside(".new"))

    def download(self, url, size, sha, target: Path, message):
        step = self.progress(message, size)
        done = failures = 0
        with target.open("wb") as out:
            while done < size:
                before = done
                try:
                    with self.web.open(url, done) as reply:
                        if done and reply.status != 206:
                            raise UpdateError("The download could not resume. Try again.")
                        while done < size:
                            data = reply.read(min(BLOCK, size - done))
                            if not data:
                                break
                            save(out, data)
                            done += len(data)
                            step(len(data))
                except urllib.error.HTTPError as error:
                    raise UpdateError(f"GitHub returned error {error.code}. Try again later.") from error
                except (OSError, http.client.HTTPException) as error:
                    self.log(f"download interrupted: {type(error).__name__}")
                # Sleep mode and weak Wi-Fi drop the connection. Continue where it stopped.
                if done < size:
                    failures = 1 if done > before else failures + 1
                    if failures >= ATTEMPTS:
                        raise UpdateError("The download stopped. Check the internet connection.")
                    for _ in range(failures * 20):
                        step(0)
                        time.sleep(0.05)
            out.flush()
            os.fsync(out.fileno())
        if not self.matches(target, size, sha, "Checking the download..."):
            raise UpdateError("The download is damaged. Try again.")

    def matches(self, target: Path, size, sha, message):
        # Read from the card: this is the file the new NRO is made of.
        digest = hashlib.sha256()
        with target.open("rb", buffering=0) as stream:
            copy(stream, size, lambda data: None, self.progress(message, size), digest)
        return digest.hexdigest() == sha
