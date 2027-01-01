"""Stage the JP companion site from a tested JP-only offline builder.

No game input or private runtime checkout is needed on the Pages runner.
Only --publish-dir changes the local pins, after desktop.py pack and before
its release commit. Running this script never uploads anything.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile
import time
from urllib.error import HTTPError
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "build"))
from desktop_release import VERSION, WEB, desktop_release, offline_builder_name
from portable_inputs import NOTICES, PORTABLE, digest


def feed(jp):
    info = {"windows": True, "reincompVersion": jp["linuxRuntime"]["reincompVersion"],
            "windowsRuntime": jp["portable"]["runtimeManifestSHA256"],
            "linuxRelease": jp["linuxRuntime"], "separateSite": True}
    if "switchRelease" in jp:
        info["switchRelease"] = jp["switchRelease"]
    if jp["portable"].get("firstLaunchSHA256"):
        info["windowsLocal"] = True
    return info


def switch_asset(region, version):
    return f"reincomp-switch-{region}-template-{version}.nro.bin"


def switch_files(release):
    """The exact two empty console templates in a multi-platform release."""
    for region, entry in (("global", release), ("jp", release.get("jp", {}))):
        pin = entry.get("switchRelease", {})
        if pin.get("region") != region or pin.get("format") != 3:
            raise ValueError(f"Stage the {region} Switch console template before publishing")
        yield switch_asset(region, release["version"]), pin


def check_switch_files(files, release):
    for name, pin in switch_files(release):
        path = files / name
        if not path.is_file() or path.stat().st_size != pin["size"] or digest(path) != pin["sha256"]:
            raise ValueError(f"Missing or incorrect release template {name}")


def check_workers(web, jp):
    if {name: digest(web / name) for name in WEB} != jp["workers"]:
        raise ValueError("The Bunker desktop workers differ from the tested JP builder")


def assets(jp):
    yield jp["browserKit"]["file"], jp["browserKit"]["sha256"]
    yield jp["linuxRuntime"]["asset"], jp["linuxRuntime"]["sha256"]
    yield jp["offline"]["file"], jp["offline"]["sha256"]


def check_files(files, jp):
    for name, sha in assets(jp):
        if Path(name).name != name or digest(files / name) != sha:
            raise ValueError(f"Missing or incorrect JP release file {name}")


def check_contents(archive, base, files, jp):
    """A candidate builder must contain only its published kit and support files."""
    expected = {base + name for name in (*files, "builder.json", "README.txt",
                                         "reincomp-builder", "reincomp-builder.exe")}
    names = archive.namelist()
    if len(names) != len(expected) or set(names) != expected:
        raise ValueError("Unexpected, missing or duplicate files in the JP builder")
    prefix = "site/windows-jp/"
    runtime = json.loads(archive.read(base + prefix + "runtime/runtime.json"))
    kit = json.loads(archive.read(base + prefix + "kit.json"))
    pins = {prefix + name: sha for name, sha in kit["files"].items()}
    pins[prefix + "kit.json"] = runtime["kitSHA256"]
    pins[prefix + "runtime/runtime.json"] = jp["portable"]["runtimeManifestSHA256"]
    for n, part in enumerate(runtime["parts"], 1):
        pins[prefix + f"runtime/runtime.part{n:03d}"] = part["sha256"]
    pins["site/bundles/notices.zip"] = NOTICES[1]
    notice_size = archive.getinfo(base + "site/bundles/notices.zip").file_size
    notice_index = json.dumps({"parts": ["notices.zip"], "size": notice_size}).encode()
    pins["site/bundles/notices.json"] = hashlib.sha256(notice_index).hexdigest()
    pins.update({"site/" + name: sha for name, sha in jp["workers"].items()})
    pins["linux/" + jp["linuxRuntime"]["asset"]] = jp["linuxRuntime"]["sha256"]
    if pins != files:
        raise ValueError("The JP builder files do not match the kit and release pins")


def stage(builder, jp, out, bunker, template=None, global_template=None):
    """Host both empty Switch templates alongside the JP kit and notice parts."""
    sys.path.insert(0, str(bunker / "web"))
    import build_site

    check_workers(bunker / "web", jp)
    if builder.name != offline_builder_name("jp") + ".zip" or digest(builder) != jp["offline"]["sha256"]:
        raise ValueError("Expected the verified JP-only offline builder")
    if out.exists() and any(out.iterdir()):
        raise ValueError("Choose an empty output directory")
    out.mkdir(parents=True, exist_ok=True)
    base = builder.stem + "/"
    info = feed(jp)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp, ZipFile(builder) as archive:
        work = Path(tmp)
        # The 1.16.x ZIPs were renamed on GitHub. Their inner folders kept the old names.
        if base + "builder.json" not in archive.namelist():
            base = builder.stem.removesuffix("-devel") + "/"
        package = json.loads(archive.read(base + "builder.json"))
        if (package["version"] != VERSION or package["bunkerVersion"] != PORTABLE["bunkerVersion"]
                or package["jp"] != {key: info[key] for key in ("windowsRuntime", "linuxRelease")}
                or "windowsRuntime" in package):
            raise ValueError("The JP builder does not match the release")
        files = package["files"]
        check_contents(archive, base, files, jp)
        for name, sha in files.items():
            if name != "site/bundles/notices.zip" and not name.startswith("site/windows-jp/"):
                with archive.open(base + name) as src:
                    if hashlib.file_digest(src, "sha256").hexdigest() != sha:
                        raise ValueError(f"Invalid JP builder file {name}")
                continue
            dest = (work / name).resolve()
            if not dest.is_relative_to(work.resolve()) or "\\" in name or ":" in name:
                raise ValueError(f"Unexpected builder path {name}")
            dest.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(base + name) as src, dest.open("xb") as target:
                shutil.copyfileobj(src, target)
            if digest(dest) != sha:
                raise ValueError(f"Invalid JP builder file {name}")
        kit = work / "site/windows-jp"
        runtime = kit / "runtime"
        notices = work / "site/bundles/notices.zip"
        if (digest(notices) != NOTICES[1] or digest(runtime / "runtime.json") != info["windowsRuntime"]
                or json.loads((runtime / "runtime.json").read_bytes())["sourceExeSHA256"] != jp["portable"]["sha256"]):
            raise ValueError("Mismatched JP runtime or notice pack")
        pin = work / "linux.json"
        pin.write_text(json.dumps(info["linuxRelease"]))
        if template:
            staged = build_site.desktop_release(out, package["bunkerVersion"], kit, runtime, pin, "jp", pages=True)
            staged["switchRelease"] = build_site.switch_release(
                out, template, "jp", pages=True, versions=(package["bunkerVersion"], VERSION))
        else:
            staged = build_site.desktop_release(out, package["bunkerVersion"], kit, runtime, pin, "jp")
        if {**staged, "separateSite": True} != info:
            raise ValueError("JP Pages metadata does not match the release")
        if global_template:
            path, expected = global_template
            pin = build_site.switch_release(out, path, "global", pages=True, versions=(package["bunkerVersion"], VERSION))
            if pin != expected:
                raise ValueError("Global Switch template does not match the release")
        build_site.notice_bundle(notices, out / "bundles")
    (out / "desktop-jp.json").write_text(json.dumps(info), encoding="utf-8")
    size = build_site.check_output(out)
    if size > 1_000_000_000:
        raise ValueError("The JP companion is too large for a single Pages deployment")
    print(f"JP companion ready in {out} ({size / 1e6:.1f} MB)")


def attach(files, lock, jp, sources, templates=None):
    """Attach the verified JP artifacts and, for Pages, the empty Switch templates."""
    release_path = files / "release.json"
    release = json.loads(release_path.read_bytes())
    pins = json.loads(lock.read_bytes())
    if (release["version"] != VERSION or release["bunker"] != jp["portable"]["bunkerVersion"]
            or release["exe"]["sha256"] != pins["portable"]["sha256"] or pins.get("jp") or release.get("jp")):
        raise ValueError("Run desktop.py pack for this release first")
    for path, (name, sha) in zip(sources, assets(jp), strict=True):
        if path.name != name or digest(path) != sha:
            raise ValueError(f"Wrong release input for {name}")
        dest = files / name
        if not dest.exists():
            shutil.copyfile(path, dest)
    check_files(files, jp)
    if pins["portable"].get("firstLaunchSHA256") or jp["portable"].get("firstLaunchSHA256"):
        # Each Pages project hosts one half. Refuse mismatched Node/tool builds
        # before deploying either half of this release.
        with ZipFile(files / release["kit"]["file"]) as global_zip, ZipFile(files / jp["browserKit"]["file"]) as jp_zip:
            kits = [json.loads(z.read("kit.json")) for z in (global_zip, jp_zip)]
            for entry, kit in zip((pins, jp), kits):
                if not entry["portable"].get("firstLaunchSHA256") or (
                        kit["firstLaunchCompiler"]["exeSHA256"] != entry["portable"]["firstLaunchSHA256"]):
                    raise ValueError("Mismatched Windows local installer pin")
            for name in ("compiler.common01", "compiler.common02"):
                if kits[0]["files"][name] != kits[1]["files"][name]:
                    raise ValueError("Windows compiler tools differ between Global and JP")
    if templates:
        release["switchRelease"] = pins["switchRelease"] = templates["global"][1]
        for region, (path, _) in templates.items():
            dest = files / switch_asset(region, VERSION)
            if not dest.exists():
                shutil.copyfile(path, dest)
        check_switch_files(files, {**release, "jp": jp})
    for file, data in ((release_path, release), (lock, pins)):
        data["jp"] = jp
        file.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")


def deploy(repo, tag, jp, gh, wait_for, live):
    """Publish the companion first. Enable JP in Bunker only after it is live."""
    started = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(time.time() - 60))
    gh("workflow", "run", "jp-pages.yml", "-R", repo, "-f", f"tag={tag}")

    def run_id():
        runs = json.loads(gh("run", "list", "-R", repo, "-w", "jp-pages.yml", "-e", "workflow_dispatch",
                             "--json", "databaseId,displayTitle,createdAt").stdout)
        title = f"JP desktop and Switch files for {tag}"
        return next((r["databaseId"] for r in runs
                     if r["displayTitle"] == title and r["createdAt"] >= started), None)
    run = wait_for("the JP companion deployment", run_id, 300, 10)
    if gh("run", "watch", str(run), "-R", repo, "--exit-status", check=False).returncode:
        raise SystemExit(f"JP deployment failed: https://github.com/{repo}/actions/runs/{run}")
    owner, name = repo.split("/")
    get = live(f"https://{owner.lower()}.github.io/{name}/")

    def ready():
        try:
            return (json.loads(get("desktop-jp.json")) == feed(jp)
                    and hashlib.sha256(get("windows-jp/runtime/runtime.json")).hexdigest() == feed(jp)["windowsRuntime"])
        except HTTPError as e:
            if e.code != 404:
                raise
    wait_for("the verified Japanese site", ready, 600, 20)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("builder", type=Path)
    p.add_argument("--bunker", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--jp-lock", type=Path, help="Candidate from release/jp.py")
    p.add_argument("--linux-runtime", type=Path)
    p.add_argument("--publish-dir", type=Path, help="Also attach JP to the local release pack and release.lock.json")
    group = p.add_mutually_exclusive_group()
    group.add_argument("--switch-dir", type=Path, help="Folder with both empty console templates for release staging")
    group.add_argument("--switch-jp-runtime", type=Path, help="Rebuild the JP site from the pinned release template")
    a = p.parse_args()
    if a.publish_dir and not (a.jp_lock and a.linux_runtime):
        p.error("--publish-dir requires --jp-lock and --linux-runtime")
    if a.publish_dir and not a.switch_dir:
        p.error("--publish-dir requires --switch-dir with both console templates")
    desktop_release("jp", a.jp_lock)
    lock = ROOT / "release.lock.json"
    release = json.loads((a.jp_lock or lock).read_bytes())
    jp = release["jp"]
    if a.jp_lock:
        jp["offline"] = {"file": a.builder.name, "sha256": digest(a.builder)}
    templates = {}
    if a.switch_dir:
        sys.path.insert(0, str(a.bunker.resolve() / "web"))
        import build_site
        versions = (jp["portable"]["bunkerVersion"], VERSION)
        for region, label in (("global", "Global"), ("jp", "JP")):
            path = a.switch_dir / f"Bunker{label}.nro"
            if a.jp_lock:
                pin = build_site.switch_release(None, path, region, pages=True, versions=versions)
            else:
                pin = (jp if region == "jp" else release)["switchRelease"]
            templates[region] = path, pin
        a.switch_jp_runtime, jp["switchRelease"] = templates["jp"]
    if "noticePack" in jp.get("switchRelease", {}) and not a.switch_dir:
        p.error("This release hosts both Switch templates. Supply --switch-dir.")
    stage(a.builder, jp, a.out.resolve(), a.bunker.resolve(), a.switch_jp_runtime, templates.get("global"))
    if a.publish_dir:
        attach(a.publish_dir, lock, jp, (a.jp_lock.with_name(jp["browserKit"]["file"]), a.linux_runtime, a.builder), templates)


if __name__ == "__main__":
    main()
