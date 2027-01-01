"""Package Bunker's prepared Python application, dependencies and unmodified web assets.

Run using Bunker's pinned Python environment. The Switch has no writable Python
import path, package installer or system site directory. Compile only the
application and the packages selected below. Leave scripts, forms, fonts and
stylesheets in their original locations for the normal static-file handler.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.metadata
import json
import marshal
import shutil
import sys
import sysconfig
import zipfile
import zlib
from pathlib import Path

PACKAGES = (
    "anyio", "click", "fastapi", "h11", "idna", "jinja2", "markupsafe", "msgpack",
    "multipart", "pydantic", "python_multipart", "starlette", "typing_extensions.py", "uvicorn",
    "Crypto/__init__.py", "Crypto/Util/__init__.py", "Crypto/Util/py3compat.py", "Crypto/Util/Padding.py",
)
SKIP = {"__pycache__", ".git", ".pytest_cache", "tests", "test"}
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "build"))
from native_release import display_labels, display_rates
from library_stories import MOD_PAGE, library_page

# Archive reads its schedules relative to the Python modules and discovers
# regional artwork by extension. Keep both outside the compiled module cache.
RESOURCES = {".css", ".csv", ".html", ".jpg", ".js", ".json", ".png", ".txt", ".webp", ".woff2", ".z"}


def notice_pin(archive: Path, expected: str) -> dict:
    """Bind the empty template to the same game notices as the desktop launchers."""
    size = archive.stat().st_size
    with archive.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    if not 0 < size <= 256 << 20 or digest != expected:
        raise ValueError("Prepare the matching Bunker notice pack with scripts/notices.py")
    return {"size": size, "sha256": digest}


def package_notices(bunker: Path, dest: Path) -> None:
    dest.mkdir(exist_ok=True)
    shutil.copyfile(bunker / "LICENSE", dest / "Bunker.txt")
    for name in ("anyio", "click", "fastapi", "h11", "idna", "jinja2", "markupsafe", "msgpack",
                 "pydantic", "python-multipart", "starlette", "typing_extensions", "uvicorn", "pycryptodome", "certifi"):
        dist = importlib.metadata.distribution(name)
        notices = [item for item in dist.files or () if
                   item.name.lower().startswith(("license", "licence", "copying", "notice"))]
        if not notices:
            raise FileNotFoundError(f"Missing license for {name} {dist.version}")
        for item in notices:
            shutil.copyfile(item.locate(), dest / f"{name}-{item.name}")


def compile_templates(app: Path, target: Path) -> None:
    """Use the same loaders, autoescaping, gettext helpers and filters as the app.

    Jinja verifies each source checksum and interpreter version before loading
    a template. Its shared cache also keys by *target* filename, including
    the Switch's device prefix. No compiled template comes from the SD card.
    """
    sys.path.insert(0, str(app.resolve()))
    try:
        import bunker_text
        from jinja2.bccache import Bucket
        from pod_template_cache import archive_templates
        from starlette.templating import Jinja2Templates

        bunker_text.install_everywhere()
        bunker_text.keep_compiled(target / "pods-templates")
        for base, group in (("lunar_base/web/templates", "calendar-templates"),
                            ("archive/templates", "archive-templates"),
                            ("external_mods", None)):
            source_dir = app / base
            archive = group == "archive-templates"
            env = (archive_templates(source_dir) if archive else Jinja2Templates(directory=str(source_dir))).env
            cache = env.bytecode_cache
            if group:
                (target / group).mkdir(parents=True, exist_ok=True)
            extensions = ["html", "js"] if base == "lunar_base/web/templates" else ["html"]
            for name in sorted(env.list_templates(extensions=extensions)):
                source = env.loader.get_source(env, name)[0]
                if f"{base}/{name}" == MOD_PAGE:
                    source = library_page(MOD_PAGE, source.encode()).decode()
                filename = f"romfs:/app/{base}/{name}"
                bucket = cache.get_bucket(env, name, filename, source)
                bucket.code = env.compile(source, name=name, filename=filename)
                if not archive:
                    cache.set_bucket(bucket)
                    if not cache._file(bucket).is_file():
                        raise RuntimeError(f"Cannot package compiled {name}")
                if group and (archive or name.startswith("calendar_") or name in
                              ("base.html", "_info.html", "_calendar_update_choice.html")):
                    # Bunker's lazy Calendar and Archive loaders key by name.
                    portable = Bucket(env, cache.get_cache_key(name), bucket.checksum)
                    portable.code = bucket.code
                    with (target / group / f"__jinja2_{portable.key}.cache").open("wb") as f:
                        portable.write_bytecode(f)
    finally:
        sys.path.pop(0)


def package_app(app: Path, output: Path, add) -> None:
    """Compile modules and preserve paths for resources opened directly at runtime."""
    for file in sorted(app.rglob("*")):
        rel = file.relative_to(app)
        if SKIP.intersection(rel.parts) or not file.is_file():
            continue
        if file.suffix == ".py":
            source = library_page(rel.as_posix(), file.read_bytes())
            add(rel.as_posix(), display_rates(source) if rel == Path("android_display.py") else source)
        elif file.name == "LICENSE" or file.suffix.lower() in RESOURCES:
            dst = output / "app" / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            if rel == Path("bunker_en.json"):
                dst.write_bytes(library_page(rel.as_posix(), display_labels(file.read_bytes())))
            elif rel.as_posix() == MOD_PAGE:
                dst.write_bytes(library_page(MOD_PAGE, file.read_bytes()))
            else:
                shutil.copyfile(file, dst)


def switch_restore_hook(src: bytes) -> bytes:
    # Bunker installs a database-swap hook but 2.16 calls the local mobile
    # implementation directly. Keep its backup, validation and retention
    # handling and route only the final swap through the platform hook.
    local = b"            swap(selected)"
    hook = b"            backup_service._swap_database(selected)"
    if src.count(local) + src.count(hook) != 1:
        raise RuntimeError("Check Bunker's restore flow before packaging it for Switch")
    return src.replace(local, hook)


def compile_package(bunker: Path, output: Path) -> None:
    if sys.version_info[:2] != (3, 11):
        raise RuntimeError("Build Pod Programs with Python 3.11.")
    app = bunker / "app"
    site = Path(sysconfig.get_path("purelib"))
    native = HERE.parents[2] / "player/native"
    if not (app / "lunar_base/web/templates/base.html").is_file():
        raise RuntimeError("Prepare Bunker's application with scripts/prepare.py first.")
    output.mkdir(parents=True, exist_ok=True)
    code = {}

    def add(name, src):
        part = name.removesuffix(".py")
        mod = part.removesuffix("/__init__").replace("/", ".")
        if mod == "android_runtime":
            src = switch_restore_hook(src)
        if mod == "uvicorn":
            # Embed the HTTP server, excluding its CLI and multiprocessing
            # supervisor. libnx cannot spawn child processes.
            src = src.replace(b"from uvicorn.main import Server, main, run", b"from uvicorn.server import Server")
            src = src.replace(b'["main", "run", "Config", "Server"]', b'["Config", "Server"]')
        source = "romfs:/app/" + name
        if mod in code:
            raise RuntimeError(f"Duplicate module {mod}")
        blob = marshal.dumps(compile(src, source, "exec", dont_inherit=True))
        code[mod] = (source, zlib.compress(blob, 6))

    for package in PACKAGES:
        root = site / package
        if not root.exists():
            raise FileNotFoundError(root)
        for file in sorted(root.rglob("*.py")) if root.is_dir() else (root,):
            if not SKIP.intersection(file.relative_to(site).parts):
                add(file.relative_to(site).as_posix(), file.read_bytes())

    # Native libraries are static on Horizon. Import their linked extension
    # modules instead of looking for loadable Linux or Windows libraries.
    add("mmap.py", (HERE / "readonly_map.py").read_bytes())
    add("lz4/__init__.py", "")
    add("lz4/block.py", "from _block import compress, decompress, LZ4BlockError")
    add("Crypto/Cipher/__init__.py", "")
    add("Crypto/Cipher/AES.py", (HERE / "cipher.py").read_bytes())
    package_app(app, output, add)
    for region in ("jp", "global"):
        plan = zlib.decompress((HERE.parent / "shaders" / (region + ".idx.z")).read_bytes())
        (output / (region + ".gles")).write_bytes(plan)
    package_notices(bunker, output / "licenses")
    compile_templates(app, output / "app")
    for src, name in ((bunker / "VERSION", "bunker.txt"), (native.parents[1] / "launcher/VERSION", "player.txt")):
        (output / name).write_text(src.read_text(encoding="utf-8").splitlines()[0], encoding="utf-8")
    # Input slots for Bunker's buildSwitchNro. A filled NRO cannot be reused
    # as a template or published to the builder.
    # Share the site's existing notice parts instead of duplicating them in
    # both templates. The updater reads the pin from its verified template.
    notices = notice_pin(bunker / "inputs/bunker-notices.zip",
                         (native.parents[1] / "launcher/notices.sha256").read_text(encoding="ascii").strip())
    (output / "notice-pack.json").write_text(json.dumps(notices), encoding="ascii")
    for name in ("base.apk", "master.bin", "original-master.bin.e", "region.txt", "notices.zip"):
        (output / name).write_bytes(f"BUNKER_NX_INPUT/{name}\n".encode())
    for name in ("resource-setup.html", "resource-setup.css"):
        shutil.copyfile(native / name, output / name)
    # The updater's HTTPS needs its own certificate authorities on the console.
    shutil.copyfile(site / "certifi/cacert.pem", output / "cacert.pem")
    for name in ("launcher.py", "nx_runtime.py", "nx_save.py", "nx_update.py", "read_ahead.py"):
        add(name, (HERE / name).read_bytes())
    # Ryujinx does not implement the browser applet. Its authenticated
    # Chromium bridge can fetch this immutable tree in one loopback trip,
    # instead of one Switch BSD connection per stylesheet, font and script.
    web = output / "app/lunar_base/web/static"
    with zipfile.ZipFile(output / "web.zip", "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for item in sorted(web.rglob("*")):
            if item.is_file() and item.suffix in (".css", ".js", ".woff2"):
                archive.write(item, item.relative_to(web).as_posix())
    (output / "packages.bin").write_bytes(marshal.dumps(code))
    shutil.copyfile(HERE / "bootstrap.py", output / "bootstrap.py")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bunker", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    compile_package(args.bunker, args.output)
