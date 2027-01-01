"""Rebuild a portable update with Bunker's published browser compiler and local inputs."""
from concurrent.futures import ThreadPoolExecutor
import contextlib
import errno
import hashlib
import hmac
import http.client
import http.server
import json
import mimetypes
import os
from pathlib import Path
import re
import secrets
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request


SITE = "https://veritr1x.github.io/bunker/"
JP_SITE = "https://veritr1x.github.io/reincomp/"
SHA = re.compile(r"[0-9a-f]{64}")
LIMIT = 4 * 1024**3
CHUNK = 1024**2


FETCH_ATTEMPTS = 4
DOWNLOADS = "update-download"  # in data. portable.go removes it when a player is installed.
RUNTIME_UNAVAILABLE_EXIT = 42  # update.go


class DownloadUnavailable(ValueError):
    """A release file did not arrive. STATUS is the site's HTTP answer, or None when the connection failed."""

    def __init__(self, problem, status=None):
        super().__init__(problem)
        self.status = status


class RuntimeUnavailable(RuntimeError):
    """The site does not serve a runtime part: the one failure that may use the compiler instead."""


class VerificationError(ValueError):
    """A file arrived whole and is not the one the release names."""


def explain(error):
    """What the player is told. update.log has the technical reason."""
    if isinstance(error, DownloadUnavailable):
        if error.status is None:
            return ("The connection dropped while the update was downloading. Check your internet connection and try "
                    "again. The download continues where it stopped.")
        return f"The update files aren’t available right now (HTTP {error.status}). Try again later."
    if isinstance(error, VerificationError):
        return "The downloaded update doesn’t match the published release, so it was not installed. Try again later."
    if isinstance(error, OSError) and error.errno == errno.ENOSPC:
        return "There isn’t enough free space for the update. Free some space and try again."
    return str(error)


def fetch(base, name, limit, digest=None, progress=None, partial=None):
    """Download one release file and continue it after a dropped connection.

    http.client returns a short body without an error when the connection
    closes early, so a cut-off download is caught by its length. Only a
    complete download with the wrong checksum fails verification. The file
    PARTIAL keeps what has arrived for a later update."""
    data = bytearray()
    if partial is not None:
        with contextlib.suppress(OSError):
            data += partial.read_bytes()[:limit]
        if digest and hashlib.sha256(data).hexdigest() == digest:
            return data

    def keep(mode, block=b""):
        nonlocal partial
        if partial is None:
            return
        try:
            with partial.open(mode) as out:
                out.write(block)
        except OSError:  # The copy on disk only saves time.
            partial = None

    problem = mismatch = status = None
    best, failures = len(data), 0
    while failures < FETCH_ATTEMPTS:
        if failures:
            time.sleep(2 * failures)
        failures += 1
        start, status = len(data), None
        request = urllib.request.Request(base + name, headers={"Range": f"bytes={start}-"} if start else {})
        try:
            with urllib.request.urlopen(request, timeout=90) as response:
                if start and not (response.status == 206 and
                                  response.headers.get("Content-Range", "").startswith(f"bytes {start}-")):
                    start = 0  # This server sends the whole file again.
                    data.clear()
                    keep("wb")
                declared = response.headers.get("Content-Length")
                length = start + int(declared) if declared and declared.isdigit() else 0
                if progress is not None:
                    progress(len(data), length, False)
                while block := response.read1(min(256 * 1024, limit + 1 - len(data))):
                    data += block
                    keep("ab", block)
                    if progress is not None:
                        progress(len(data), length, False)
                    if len(data) > limit:
                        break
        except urllib.error.HTTPError as error:
            status, problem = error.code, f"Could not download {name}: HTTP {error.code}"
            if error.code == 416:
                data.clear()
                keep("wb")
            elif error.code < 500 and error.code not in (408, 429):
                break
            continue
        except (OSError, http.client.HTTPException) as error:
            problem = f"Could not download {name}: {error}"
            if len(data) >= best + CHUNK:  # A slow, unsteady connection still gets there.
                best, failures = len(data), 1
            continue
        if len(data) <= limit and len(data) < length:
            problem = f"The download of {name} was cut off ({len(data)} of {length} bytes)."
            if len(data) >= best + CHUNK:
                best, failures = len(data), 1
            continue
        if len(data) > limit or digest and hashlib.sha256(data).hexdigest() != digest:
            mismatch = "Release file failed verification: " + name
            oversized = len(data) > limit
            data.clear()
            keep("wb")
            if oversized:
                break
            continue
        if progress is not None:
            progress(len(data), len(data), True)
        return data
    # A later outage must not hide a complete response with a wrong checksum.
    if mismatch:
        raise VerificationError(mismatch)
    raise DownloadUnavailable(problem, status)


def remote_size(base, name):
    """A release file's length, or None when the site does not say."""
    with contextlib.suppress(OSError, ValueError, http.client.HTTPException):
        with urllib.request.urlopen(urllib.request.Request(base + name, method="HEAD"), timeout=10) as response:
            return int(response.headers.get("Content-Length", ""))
    return None


def edge_path():
    for variable in ("ProgramFiles(x86)", "ProgramFiles", "LOCALAPPDATA"):
        edge = Path(os.environ.get(variable, "")) / "Microsoft/Edge/Application/msedge.exe"
        if edge.is_file():
            return edge
    raise FileNotFoundError("Install Microsoft Edge to build this update.")


@contextlib.contextmanager
def browser_job(args):
    """Own only this build's Edge process tree, including a relaunched browser."""
    import _winapi
    import ctypes as c
    from ctypes import wintypes as w

    class BasicLimits(c.Structure):
        _fields_ = [("time_limits", c.c_int64 * 2), ("flags", w.DWORD),
                    ("working_set_limits", c.c_size_t * 2), ("active_limit", w.DWORD),
                    ("affinity", c.c_size_t), ("priority", w.DWORD), ("scheduling", w.DWORD)]

    class ExtendedLimits(c.Structure):
        _fields_ = [("basic", BasicLimits), ("io_counters", c.c_uint64 * 6),
                    ("memory_limits", c.c_size_t * 4)]

    class BasicAccounting(c.Structure):
        _fields_ = [("times", c.c_int64 * 4), ("page_faults", w.DWORD), ("total", w.DWORD),
                    ("active", w.DWORD), ("terminated", w.DWORD)]

    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.CreateJobObjectW.restype = w.HANDLE
    job = w.HANDLE(kernel.CreateJobObjectW(None, None))
    if not job:
        raise c.WinError(c.get_last_error())

    def active():
        info = BasicAccounting()
        if not kernel.QueryInformationJobObject(job, 1, c.byref(info), c.sizeof(info), None):
            raise c.WinError(c.get_last_error())
        return info.active != 0

    try:
        limits = ExtendedLimits()
        limits.basic.flags = 0x2000  # JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if not kernel.SetInformationJobObject(job, 9, c.byref(limits), c.sizeof(limits)):
            raise c.WinError(c.get_last_error())
        # Assign Edge before its first thread can spawn another process and exit.
        process, thread, _, _ = _winapi.CreateProcess(str(args[0]), subprocess.list2cmdline(args),
            None, None, False, 0x4 | subprocess.CREATE_NO_WINDOW, None, None, subprocess.STARTUPINFO())
        try:
            if not kernel.AssignProcessToJobObject(job, w.HANDLE(process)):
                error = c.WinError(c.get_last_error())
                _winapi.TerminateProcess(process, 1)
                raise error
            if kernel.ResumeThread(w.HANDLE(thread)) == -1:
                raise c.WinError(c.get_last_error())
        finally:
            _winapi.CloseHandle(thread)
            _winapi.CloseHandle(process)
        try:
            yield active
        finally:
            if not kernel.TerminateJobObject(job, 0):
                raise c.WinError(c.get_last_error())
            # Let the browser release its private profile before removing it.
            deadline = time.monotonic() + 5
            while active() and time.monotonic() < deadline:
                time.sleep(.05)
    finally:
        _winapi.CloseHandle(job.value)


def rebuild(root, output, version, manifest_hash, base=SITE, cancel=None, expected_exe=None, launcher_origin=None,
            compile_locally=False):
    if launcher_origin is not None and not re.fullmatch(r"http://127\.0\.0\.1:[0-9]{1,5}", launcher_origin):
        raise ValueError("Invalid launcher origin")
    if not SHA.fullmatch(manifest_hash):
        raise ValueError("Invalid Windows runtime digest")
    region = "jp" if root.name == ".bunker-player-jp" else "global"
    log = root / "data/update.log"
    if not compile_locally:
        with contextlib.suppress(OSError):
            log.unlink()

    def record(text):
        with contextlib.suppress(OSError), log.open("a", encoding="utf-8") as out:
            out.write(time.strftime("%H:%M:%S ") + text + "\n")

    record(f"Building the player for Bunker {version}" + (" with the compiler" if compile_locally else ""))

    # Keep the private worker's URLs stable. Only the verified upstream kit
    # differs between editions. Both use the same Bunker notices.
    def remote(key):
        if region == "jp" and key.startswith("windows/"):
            return "windows-jp/" + key[len("windows/"):]
        return key

    runtime_bytes = fetch(base, remote("windows/runtime/runtime.json"), CHUNK, manifest_hash)
    runtime = json.loads(runtime_bytes)
    expected = runtime["sourceExeSHA256"]
    if not SHA.fullmatch(expected) or not SHA.fullmatch(runtime["kitSHA256"]):
        raise ValueError("Invalid Windows release manifest")
    kit_bytes = fetch(base, remote("windows/kit.json"), CHUNK, runtime["kitSHA256"])
    kit = json.loads(kit_bytes)
    if compile_locally:
        expected = kit.get("firstLaunchCompiler", {}).get("exeSHA256", "")
        if not expected_exe or not SHA.fullmatch(expected):
            raise ValueError("This release has no verified local compiler")
    if expected_exe is not None and expected != expected_exe:
        raise ValueError("The Windows runtime does not match the published reincomp player")
    if kit["bunkerVersion"] != version or kit.get("preparedRuntimeFormat") != 1 or kit.get("region", "global") != region:
        raise ValueError("The Windows kit does not match this release")

    def source(key):
        if base in (SITE, JP_SITE):
            if key == "windows/compiler.common01":
                return SITE, key
            if key == "windows/compiler.common02":
                return JP_SITE, "windows-jp/compiler.common02"
        return base, remote(key)

    files = {"windows/" + key: digest for key, digest in kit["files"].items()
             if re.fullmatch(r"[\w.+/-]+", key) and ".." not in key.split("/") and SHA.fullmatch(digest)}
    # Runtime parts are checked and kept in both modes, so the compiler package
    # never discards what an unfinished download already has.
    runtime_parts = {}
    for i, part in enumerate(runtime["parts"], 1):
        if not SHA.fullmatch(part["sha256"]):
            raise ValueError("Invalid runtime part checksum")
        runtime_parts[f"windows/runtime/runtime.part{i:03}"] = part
    if not compile_locally:
        files.update({key: part["sha256"] for key, part in runtime_parts.items()})
    notices = json.loads(fetch(base, "bundles/notices.json", CHUNK))
    inputs = {"apk": root / "data/game-sound.apk", "master": root / "data/original-master.bin.e"}
    pack, installed = str(notices.get("sha256", "")), root / "game/notices.zip"
    if SHA.fullmatch(pack) and installed.is_file() and installed.stat().st_size == notices.get("size"):
        with installed.open("rb") as current:
            if hashlib.file_digest(current, "sha256").hexdigest() == pack:
                notices["parts"] = [installed.name]
                inputs["bundles/" + installed.name] = installed
    notice_parts = {"bundles/" + p for p in notices["parts"] if re.fullmatch(r"notices\.zip(?:\.\d+)?", p)} - set(inputs)
    memory = {"windows/runtime/runtime.json": runtime_bytes, "windows/kit.json": kit_bytes,
              "bundles/notices.json": json.dumps(notices).encode()}

    # Large files are kept until an update is installed: a dropped connection,
    # a canceled update or a closed launcher continues from what has arrived.
    compiler_parts = {"windows/" + name for name in kit.get("firstLaunchCompiler", {}).get("parts", [])}
    large = notice_parts | {key for key in files if key.startswith(("windows/player.part", "windows/runtime/runtime.part",
                            "windows/pyodide/")) or compile_locally and key in compiler_parts}
    downloads = root / "data" / DOWNLOADS

    def kept(key):
        digest = files.get(key)
        if digest:
            return downloads / digest
        # The pack names one digest for all its parts.
        name = f"{pack}-{key.split('/')[-1]}".replace(".", "-")
        return downloads / name if SHA.fullmatch(pack) and key in notice_parts else None

    wanted = {kept(key) for key in large | compiler_parts & set(files)} | {downloads / p["sha256"] for p in runtime_parts.values()}
    with contextlib.suppress(OSError):
        for old in downloads.iterdir():
            if old.with_suffix("") not in wanted and old not in wanted:
                old.unlink()
    with contextlib.suppress(OSError):
        downloads.mkdir(parents=True, exist_ok=True)
    sizes = {key: part["size"] for key, part in runtime_parts.items() if key in files}
    unknown = [key for key in large if key not in sizes]
    with ThreadPoolExecutor(max_workers=8) as pool:
        sizes.update({key: size for key, size in zip(unknown, pool.map(lambda key: remote_size(*source(key)), unknown)) if size})
    arrived, complete = {}, set()
    for key in large:
        path = kept(key)
        with contextlib.suppress(OSError):
            if path and path.is_file():
                arrived[key] = path.stat().st_size
            elif path and (partial := path.with_suffix(".part")).is_file():
                arrived[key] = partial.stat().st_size
    # The package is built once, then cut into the EXE and its PAK before the old pair goes.
    package = sum(sizes.values()) + sum(path.stat().st_size for path in inputs.values() if path.is_file())
    needed = 2 * package + max(0, sum(sizes.values()) - sum(arrived.values()))
    if shutil.disk_usage(output.parent).free < needed:
        raise RuntimeError(f"The update needs {needed / 1024**3:.1f} GB of free space on {output.drive or 'this drive'}. "
                           "Free some space and try again.")
    prefix = "/" + secrets.token_hex(24) + "/"
    worker = b"""
import {compileWindows} from './windows/compiler.mjs';
const read = async name => { const r=await fetch(name); if(!r.ok)throw Error('Could not read '+name); return r.blob(); };
try {
  const blob=await compileWindows({apk:await read('apk'),master:await read('master'),
    preparedRuntime:HASH,compileLocally:LOCAL,proxyProgress:true,log:value=>fetch('progress',{method:'POST',body:value})});
  const r=await fetch('result',{method:'POST',body:blob});
  if(!r.ok)throw Error(await r.text());
} catch(e) { await fetch('failed',{method:'POST',body:String(e.message||e)}); }
""".replace(b"HASH", json.dumps(manifest_hash).encode()).replace(b"LOCAL", json.dumps(compile_locally).encode())
    memory.update({"": b'<script src="start.js"></script>', "build.mjs": worker,
                   "start.js": b"new Worker('./build.mjs',{type:'module'}).onerror=e=>fetch('failed',{method:'POST',body:e.message});"})
    finished = threading.Event()
    worker_loaded = threading.Event()
    failure = []
    last_activity, last_shown = time.monotonic(), 0

    def show(now=False):
        """One bar for everything the update downloads."""
        nonlocal last_shown
        total, count = sum(sizes.values()), sum(arrived.values())
        if not total or not now and time.monotonic() - last_shown < .4:
            return
        last_shown = time.monotonic()
        if all(key in complete or key.startswith("windows/pyodide/") for key in large):
            print("Building the new version…", flush=True)
        elif count >= total:  # What an earlier update kept is read and checked again.
            print("Checking the download…", flush=True)
        else:
            print(f"Downloading the update · {min(99, count * 100 // total)}% · "
                  f"{min(count, total) / CHUNK:.1f} / {total / CHUNK:.1f} MB", flush=True)

    def load(key):
        nonlocal last_activity
        path, digest = kept(key) if key in large else None, files.get(key)
        if path and path.is_file():
            body = path.read_bytes()
            if not digest or hashlib.sha256(body).hexdigest() == digest:
                sizes[key] = arrived[key] = len(body)
                complete.add(key)
                show(True)
                return body
            path.unlink()

        def report(count, length, verified):
            nonlocal last_activity
            last_activity = time.monotonic()
            if cancel and cancel.is_set():
                raise RuntimeError("Update canceled")
            if key not in large:
                return
            arrived[key] = count
            if length:
                sizes[key] = length
            if verified:
                complete.add(key)
            show(verified)

        partial = path and path.with_suffix(".part")
        try:
            body = fetch(*source(key), 128 * CHUNK, digest, report, partial)
        except DownloadUnavailable as error:
            record(str(error))
            # The site answered without this part. A lost connection would fail the
            # compiler's download too, and trying again costs less than compiling.
            if key in runtime_parts and error.status is not None and not (cancel and cancel.is_set()):
                raise RuntimeUnavailable(str(error)) from error
            raise
        if partial:
            with contextlib.suppress(OSError):
                os.replace(partial, path)
        record(f"Downloaded {key} ({len(body)} bytes)")
        return body

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, code, length, mime="text/plain"):
            self.send_response(code)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(length))
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Security-Policy", "default-src 'none'; script-src 'self' 'unsafe-eval'; "
                             "worker-src 'self' blob:; connect-src 'self'; frame-ancestors " + (launcher_origin or "'none'"))
            self.end_headers()

        def route(self):
            if self.headers.get("Host") == authority and self.path.startswith(prefix):
                return self.path[len(prefix):]
            return None

        def do_GET(self):
            nonlocal last_activity
            last_activity = time.monotonic()
            key = self.route()
            if key == "build.mjs":
                worker_loaded.set()
            if key not in inputs and key not in memory and key not in files and key not in notice_parts:
                self.reply(404, 0)
                return
            try:
                if key in inputs:
                    with inputs[key].open("rb") as src:
                        self.reply(200, os.fstat(src.fileno()).st_size, "application/octet-stream")
                        shutil.copyfileobj(src, self.wfile, CHUNK)
                    return
                body = memory[key] if key in memory else load(key)
                mime = ("application/javascript" if key.endswith((".js", ".mjs")) else
                        "text/html" if not key else mimetypes.guess_type(key)[0] or "application/octet-stream")
                self.reply(200, len(body), mime)
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                return
            except Exception as err:
                failure.append(err)
                finished.set()

        def do_POST(self):
            nonlocal last_activity
            key = self.route()
            if key not in ("progress", "failed", "result") or self.headers.get("Origin") != "http://" + authority:
                self.reply(403, 0)
                return
            try:
                last_activity = time.monotonic()
                size = int(self.headers.get("Content-Length", "-1"))
                if size < 0 or size > (LIMIT if key == "result" else 8192):
                    raise ValueError("Invalid update response size")
                if key == "result":
                    print("Checking the new version…", flush=True)
                    digest = hashlib.sha256()
                    with output.open("xb") as out:
                        while size:
                            block = self.rfile.read(min(size, CHUNK))
                            if not block:
                                raise ValueError("Incomplete Windows update")
                            size -= len(block)
                            last_activity = time.monotonic()
                            digest.update(block)
                            out.write(block)
                        out.flush()
                        os.fsync(out.fileno())
                    if not hmac.compare_digest(digest.hexdigest(), expected):
                        # A kept file without a digest of its own may be the damaged one.
                        shutil.rmtree(downloads, ignore_errors=True)
                        raise VerificationError("The rebuilt executable differs from the published release")
                else:
                    message = self.rfile.read(size).decode("utf-8", "replace")
                    if key == "failed":
                        raise ValueError(message)
                    record(message)
                self.reply(200, 0)
            except Exception as err:
                failure.append(err)
                self.reply(400, 0)
            finally:
                if key != "progress" or failure:
                    finished.set()

    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        authority = "127.0.0.1:" + str(server.server_port)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            url = "http://" + authority + prefix
            with contextlib.ExitStack() as stack:
                browser_active = None
                show(True)
                if launcher_origin:
                    print("UPDATE_PAGE " + url, flush=True)
                else:
                    # Standalone developer builds have no launcher window.
                    profile = stack.enter_context(tempfile.TemporaryDirectory(prefix="bunker-update-edge-", ignore_cleanup_errors=True))
                    browser_active = stack.enter_context(browser_job([
                        edge_path(), "--headless=new", "--no-first-run", "--disable-extensions",
                        "--disable-background-networking", "--disable-sync", "--no-proxy-server",
                        "--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1", "--user-data-dir=" + profile, url]))
                start = time.monotonic()
                while not finished.wait(.5):
                    if cancel and cancel.is_set():
                        raise RuntimeError("Update canceled")
                    if launcher_origin and not worker_loaded.is_set() and time.monotonic() - start > 90:
                        raise RuntimeError("The launcher could not open the update page. Reopen the launcher and try again.")
                    if (browser_active and not browser_active()) or time.monotonic() - last_activity > 1800:
                        raise RuntimeError("The update stopped responding. Reopen the launcher and try again.")
                if failure:
                    record(f"Stopped: {failure[0]}")
                    raise failure[0]
        finally:
            server.shutdown()
    return expected


RENAME_TIMEOUT = 60


def rename_error(step, error):
    code = getattr(error, "winerror", None)
    if code in (32, 33):
        reason = "Another program, such as antivirus, is holding the file open. Close it and try again."
    elif code == 5:
        reason = "Access denied. Check that you can write to the player folder."
    else:
        reason = error.strerror or str(error)
    return f"{reason} [{step} failed (WinError {code})]" if code is not None else f"{step} failed: {error}"


def retry_rename(step, operation):
    deadline = time.monotonic() + RENAME_TIMEOUT
    while True:
        try:
            operation()
            return
        except OSError as error:
            if getattr(error, "winerror", None) not in (32, 33) or time.monotonic() >= deadline:
                raise RuntimeError(rename_error(step, error)) from error
            time.sleep(.25)


def restore_player_name(old, exe):
    """Recover even if a scanner permits reading old.exe but denies renaming it."""
    try:
        os.link(old, exe)
    except FileExistsError:
        raise
    except OSError:
        # Filesystems without hard links can still publish a complete copy.
        recovery = old.with_name("restore.exe")
        shutil.copy2(old, recovery)
        os.rename(recovery, exe)


def swap_player(stage, exe, old):
    def install():
        # Windows permits moving a running image to a free name. Never replace
        # an existing backup or a file another process created at the target.
        retry_rename("move old aside", lambda: os.rename(exe, old))
        try:
            os.rename(stage, exe)
        except OSError as install_error:
            # Restore the launchable name *before* waiting for the next attempt.
            try:
                retry_rename("rollback", lambda: os.rename(old, exe))
            except RuntimeError as rollback_error:
                try:
                    restore_player_name(old, exe)
                except OSError as recovery_error:
                    raise RuntimeError(f"{rename_error('move new in', install_error)}\n{rollback_error}\n"
                                       f"Original player kept at {old}. {recovery_error}") from recovery_error
                if stage.name == "player.exe":
                    with contextlib.suppress(OSError):
                        stage.unlink()
                raise RuntimeError(f"{rename_error('move new in', install_error)}\n{rollback_error}\n"
                                   "The original player was restored.") from rollback_error
            raise

    retry_rename("move new in", install)


def split_package(stage):
    """Cut a rebuilt one-file player where its executable ends. The package moves to player.pak beside it."""
    size = stage.stat().st_size
    with stage.open("r+b") as source:
        source.seek(max(size - 28, 0))
        footer = source.read(28)
        magic, manifest, body = struct.unpack("<16sIQ", footer) if len(footer) == 28 else (b"", 0, 0)
        start = size - 28 - manifest - body
        if magic != b"BUNKER.WINDOWS.1" or start <= 0:
            raise ValueError("The staged game update has no player package")
        data = stage.with_name("player.pak")
        with data.open("xb") as out:
            source.seek(start)
            shutil.copyfileobj(source, out, CHUNK)
            out.flush()
            os.fsync(out.fileno())
        source.truncate(start)
        source.flush()
        os.fsync(source.fileno())
    return data


def check_package_access(current):
    """Ask Windows for rename access without changing the existing package."""
    import _winapi
    import stat
    if current.stat().st_file_attributes & stat.FILE_ATTRIBUTE_READONLY:
        raise RuntimeError(f"{current.name} is read-only. Clear Read-only in its Properties and retry the update.")
    # MoveFileEx can report ACCESS_DENIED for a destination opened without
    # delete sharing. CreateFile distinguishes this from a permission failure.
    delete, share_all = 0x10000, 0x7
    handle = _winapi.CreateFile(str(current), delete, share_all, 0, _winapi.OPEN_EXISTING, 0, 0)
    _winapi.CloseHandle(handle)


def swap_split_player(stage, exe, current, old):
    data = split_package(stage)

    def install():
        check_package_access(current)
        # Keep the old package intact until both executable renames succeed.
        swap_player(stage, exe, old)
        try:
            os.replace(data, current)
        except OSError as error:
            # Restore the original pair before waiting on a newly acquired lock.
            try:
                swap_player(old, exe, stage)
            except RuntimeError as rollback:
                raise RuntimeError(f"{rename_error('replace ' + current.name, error)}\n"
                                   f"Could not restore the previous launcher from {old}. {rollback}") from rollback
            if getattr(error, "winerror", None) == 5:
                check_package_access(current)
            raise

    retry_rename("replace " + current.name, install)


def apply_update(stage, exe, digest, parent, args, guard=None, root=None):
    """Swap the staged player in once PARENT has ended, then start it with ARGS.

    Without a PARENT nothing is waited for, and without ARGS nothing is started:
    the launcher's -update swaps the players while it runs, and stays closed."""
    import ctypes
    from ctypes import wintypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x100000, False, parent) if parent else None
    if handle:
        try:
            if kernel.WaitForSingleObject(handle, 120000) != 0:
                raise TimeoutError("The previous game is still open")
        finally:
            kernel.CloseHandle(handle)
    with stage.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != digest:
            raise ValueError("The staged game update changed")
    current = exe.with_suffix(".pak")
    old = stage.with_name("old.exe")
    if current.is_file():
        swap_split_player(stage, exe, current, old)
    else:
        swap_player(stage, exe, old)
    # Clear prior failures only after both renames succeed, before the new
    # launcher can read an old error and display it as the current result.
    data = (root or exe.parent / ".bunker-player") / "data"
    for name in ("update-error.txt", "last-update-error.log"):
        with contextlib.suppress(OSError):
            (data / name).unlink()
    if guard is not None:
        # CPython's standard streams do not own their underlying descriptors.
        os.close(guard.fileno())
    if stage.parent.parent == exe.parent and stage.parent.name.startswith((".bunker-update-", ".bunker-jp-update-")):
        for name in ("old.exe", ".active", "update.py"):
            with contextlib.suppress(OSError):
                (stage.parent / name).unlink()
        with contextlib.suppress(OSError):
            stage.parent.rmdir()
    return subprocess.Popen([exe, *args], cwd=exe.parent) if args is not None else None


if __name__ == "__main__":
    mode, root, *args = sys.argv[1:]
    root = Path(root)
    try:
        if mode == "build":
            cancel = threading.Event()
            def watch_launcher():
                os.read(0, 1)
                cancel.set()
            threading.Thread(target=watch_launcher, daemon=True).start()
            base = JP_SITE if "jp-site" in args[5:] and root.name == ".bunker-player-jp" else SITE
            # Without a launcher window to show the builder, it runs in Microsoft Edge.
            print("VERIFIED " + rebuild(root, Path(args[0]), args[1], args[2], cancel=cancel, base=base,
                                        expected_exe=args[3], launcher_origin=args[4] or None,
                                        compile_locally="local" in args[5:]), flush=True)
        elif mode == "apply":
            apply_update(Path(args[0]), Path(args[1]), args[2], int(args[3]), args[4:], guard=sys.stdin, root=root)
        elif mode == "install":
            # The launcher waits for this and reports a failure itself.
            apply_update(Path(args[0]), Path(args[1]), args[2], None, None, root=root)
        else:
            raise ValueError("Unknown update operation")
    except RuntimeUnavailable:
        print("Part of the update isn’t available right now. Try again later.", file=sys.stderr)
        sys.exit(RUNTIME_UNAVAILABLE_EXIT)
    except Exception as error:
        if mode == "apply":
            (root / "data/update-error.txt").write_text(explain(error), encoding="utf-8")
        sys.exit(explain(error))
