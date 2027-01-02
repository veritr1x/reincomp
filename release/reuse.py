"""Take the game code of the previous release into the next one, when nothing it is made from changed.

The translated game (GuestRuntime.dll on Windows, GameAssembly.so on Linux), the
Linux graphics plugins and the Linux Bunker window take hours to build. A release
that changes only the launcher, the server, the pages or the setup does not touch
them. This module decides whether they may be taken from the previous release:

- The previous release is the one release.lock.json and bunker.lock.json still
  describe. Its files must have exactly the published SHA-256.
- No source of the game code may have changed since that release, here or in
  Bunker. OUTSIDE lists what is not game code. Every other path stops the reuse,
  so a new folder counts as game code until it is listed.
- On Windows the kit is rebuilt as always. Each file the translated runtime is
  made from must come out byte for byte as in the previous kit.

ADAPTER lists the sources of the player's own code around the game. On Windows that is GameAssembly.dll
and EngineCalls.dll, which are built with every kit, so they may change there. On Linux it is linked into
the translated game: when they change, GameAssembly.so has to be built again, and only the rest is taken
from the previous release. WINDOW does the same for the Linux Bunker window. A file in both needs both.

The Japanese player has no stage of its own in desktop.py:

    python release/reuse.py jp --apk APK --master MASTER --previous-kit ZIP --runtime DIR --out DIR
"""
import argparse
from fnmatch import fnmatchcase
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT/'build'), str(ROOT/'player/native'), str(ROOT/'recompiler/web')]

# Not part of the game code. Patterns match whole paths, and * crosses folders.
OUTSIDE = {
    # The last three lines are WindowsPlayer.exe, which starts the game on Windows and hands its shaders to the
    # driver, and tools/shader-builder, which does that on Linux. Every release builds both again.
    'reincomp': ('*.md', '.github/*', 'docs/*', 'release/*', 'launcher/*', 'switch/*', '*/tests/*',
                 'release.lock.json', 'bunker.lock.json', 'bunker.shared.json',
                 'build/offline_builder/*', 'build/recomplauncher/*', 'build/desktop_release.py',
                 'build/first_launch.py', 'build/portable*',
                 'player/linux/web_runtime.py', 'player/linux/bunker_runtime.py', 'player/linux/web_launch.py',
                 'player/native/resource-setup.*', 'player/native/resource_setup.py',
                 'recompiler/web/compiler.mjs', 'recompiler/web/package-exe.mjs',
                 'player/native/shader-build.h', 'player/native/shader-build-windows.h', 'player/native/shader-draw.h',
                 'player/linux/shader-builder.cpp', 'player/native/player-entry.cpp', 'player/native/program-source.h',
                 'player/native/shared-folders.h',
                 'player/native/automate.py'),         # drives a running player; no player contains it
    'bunker': ('*.md', 'VERSION', '.github/*', 'docs/*', 'app/*', 'ios/*', 'overlays/*', 'translations/*', 'web/*',
               'windows/*', '*/tests/*', 'android/app/*',
               'android/tools/build_native.sh'),      # only the APK's own libraries, by scripts/build.py and CI
}
# Compiled into GameAssembly (and EngineCalls.dll) only. Everything else of a release stays as it is when these change.
ADAPTER = {
    'reincomp': ('player/linux/CMakeLists.txt', 'player/native/compile_player.py',
                 # the controller and the mouse, and the Bunker's page over the game on Windows (bunker_view.cpp is
                 # also in GuestRuntime.dll, whose objects the build compares: what it adds there is refused)
                 'player/native/desktop-input.h', 'player/native/mouse-cursor.h', 'player/native/player-window.h',
                 'player/native/pointer-aside.h', 'host/web_controller.h', 'host/bunker_navigation.h',
                 'host/bunker_view.cpp',
                 'player/linux/desktop_input.h', 'player/linux/play_controller.h', 'player/linux/linux_pad.h',
                 'player/linux/game_assembly.cpp',      # runs the callbacks of the player's code in the game's own code
                 'player/native/pad-native.h', 'player/native/desktop-focus.h', 'player/native/desktop-skip.h',
                 'player/native/battle-mouse.h', 'player/native/control_bindings.h', 'player/native/control_hints.h',
                 # what the player draws and does in a real-time battle, and the calls into it each frame
                 'host/real_time_art.h', 'host/real_time_camera.h', 'host/real_time_scene.h', 'host/real_time_view.h',
                 'player/native/native-frame-log.h', 'player/linux/play_core.cpp', 'player/linux/header_button.cpp'),
    'bunker': ('native/ui/story_*', 'native/battle/battle_mods*', 'native/real_time/*',
               'native/input/controller_*', 'native/input/control_bindings.h', 'native/input/mobile_bindings.h',
               'native/input/pad-native.h',
               'native/input/desktop-focus.h', 'native/input/desktop-skip.h'),
}
# Compiled into bunker-window, the program that shows the Bunker over the game on Linux.
WINDOW = {
    'reincomp': ('player/linux/bunker_window/*', 'player/linux/bundle_webkit.py', 'player/native/pointer-aside.h'),
    'bunker': (),
}
# Kit files that do not reach GuestRuntime.dll: the player package, the compiler offered as a
# fallback, and the scripts that assemble the EXE around the runtime.
PACKAGING = ('player.json', 'player.part*', 'compiler.*', 'package-exe.mjs', 'master-worker.js', 'master_digest.py',
             'patch_masterdata.py')
# The Linux files that are compiled from the sources above or downloaded for them.
LINUX_TOOLS = ('Fsr31.so', 'libffx_backend_vk_x64.so', 'libnvidia-ngx-dlss.so.*')
LINUX_LICENSES = ('LICENSE.fidelityfx-linux.txt', 'LICENSE.nvidia-dlss.txt')


def read(path):
    return json.loads(Path(path).read_bytes())


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def previous_release(root=ROOT):
    """(Bunker, reincomp) versions of the release that the pins describe."""
    kit = read(root/'bunker.lock.json')['bunker']['browserKit']['file']
    match = re.fullmatch(r'bunker-windows-browser-(\d+\.\d+\.\d+)-reincomp-(\d+\.\d+\.\d+)\.zip', kit)
    if not match:
        raise SystemExit('bunker.lock.json browserKit does not name a release kit: ' + kit)
    return match.groups()


def changed_sources(checkout, tag, outside):
    """Files of CHECKOUT that differ from TAG, committed or not, and could be part of the game code."""
    def git(*args):
        done = subprocess.run(['git', '-C', str(checkout), *args], capture_output=True, text=True)
        if done.returncode:
            raise SystemExit(f'git {" ".join(args)} failed in {checkout}:\n{done.stderr.strip()}')
        return done.stdout
    # Without rename detection a file moved out of the game code counts too.
    names = git('diff', '--name-only', '--no-renames', '-z', f'refs/tags/{tag}').split('\0')
    return sorted(name for name in names if name and not any(fnmatchcase(name, pattern) for pattern in outside))


def check_sources(bunker, root=ROOT, adapter=False, window=False):
    """Stop unless the game code's sources are those of the previous release. Returns its versions.

    With ADAPTER the caller has GameAssembly built from this checkout, so its own sources may differ.
    With WINDOW it has the Linux Bunker window built from it, or takes nothing of Linux."""
    versions = previous_release(root)

    def rebuilt(name, path):
        parts = [given for lists, given in ((ADAPTER, adapter), (WINDOW, window))
                 if any(fnmatchcase(path, pattern) for pattern in lists[name])]
        return parts and all(parts)
    found = [f'{name}/{path}' for name, checkout, version in
             (('bunker', bunker, versions[0]), ('reincomp', root, versions[1]))
             for path in changed_sources(checkout, 'v'+version, OUTSIDE[name]) if not rebuilt(name, path)]
    if found:
        raise SystemExit(f'Build the game code: these changed since reincomp {versions[1]} and may be part of it.\n- '
                         + '\n- '.join(found[:40]) + (f'\n... and {len(found) - 40} more' if len(found) > 40 else ''))
    return versions


def check_runtime(folder, portable):
    """The previous release's prepared Windows runtime, complete and as published."""
    if digest(folder/'runtime.json') != portable['runtimeManifestSHA256']:
        raise SystemExit(f'{folder} is not the runtime that release.lock.json pins')
    manifest = read(folder/'runtime.json')
    if manifest['sourceExeSHA256'] != portable['sha256']:
        raise SystemExit('The prepared runtime belongs to another player')
    for number, part in enumerate(manifest['parts'], 1):
        path = folder/f'runtime.part{number:03d}'
        if not path.is_file() or path.stat().st_size != part['size'] or digest(path) != part['sha256']:
            raise SystemExit(f'{path.name} is missing or damaged')
    return manifest


def check_kit(kit, previous_zip):
    """Stop unless the rebuilt kit compiles and links the same runtime as the previous one."""
    with ZipFile(previous_zip) as archive:
        before = json.loads(archive.read('kit.json'))['files']
    after = read(kit/'kit.json')['files']
    changed = sorted(name for name in before.keys() | after.keys() if before.get(name) != after.get(name)
                     and not any(fnmatchcase(name, pattern) for pattern in PACKAGING))
    if changed:
        raise SystemExit('Build the game code: these kit files differ from the previous release.\n- ' + '\n- '.join(changed))
    return len(before)


def player(node, site, apk, master, exe, runtime):
    """The EXE that the web builder and the updater assemble around a prepared runtime."""
    subprocess.run([str(a) for a in (node, ROOT/'build/portable_prepared.mjs', site, apk, master, exe, runtime)], check=True)
    return digest(exe)


def unpack_linux(archive, region, bunker, out, root=ROOT, assembly=None, window=None):
    """Unpack the game code of the previous Linux runtime, after every check.

    ASSEMBLY is a GameAssembly.so and WINDOW a folder with the Bunker window, both built from this checkout,
    to go in place of the previous ones."""
    lock = read(root/'release.lock.json')
    pin = (lock['jp'] if region == 'jp' else lock)['linuxRuntime']
    if archive.name != pin['asset'] or archive.stat().st_size != pin['size'] or digest(archive) != pin['sha256']:
        raise SystemExit(f'{archive} is not the {region} runtime that release.lock.json pins ({pin["asset"]})')
    versions = check_sources(bunker, root, adapter=assembly is not None, window=window is not None)
    if out.exists():
        raise SystemExit(f'Choose a new folder for the previous runtime: {out}')
    out.mkdir(parents=True)
    wanted = ('GameAssembly.so', 'UnityPlayer.so', 'Reincarnation.x86_64', 'Reincarnation_Data/*', 'licenses/firebase/*',
              'licenses/grpc/*', 'licenses/Remill-LICENSE', *(() if window else ('bunker-window', 'webkit/*')),
              *('tools/'+name for name in LINUX_TOOLS), *('licenses/'+name for name in LINUX_LICENSES))
    with tarfile.open(archive, 'r|gz') as package:
        for member in package:
            if any(fnmatchcase(member.name, pattern) for pattern in wanted):
                package.extract(member, out, filter='data')
    if assembly:
        shutil.copyfile(assembly, out/'GameAssembly.so')
    return versions


def copy_graphics(previous, runtime):
    """The upscalers, in place of compiling them."""
    for folder, patterns in (('tools', LINUX_TOOLS), ('licenses', LINUX_LICENSES)):
        for pattern in patterns:
            found = sorted((previous/folder).glob(pattern))
            if len(found) != 1:
                raise SystemExit(f'The previous runtime has {len(found)} files for {folder}/{pattern}')
            shutil.copy2(found[0], runtime/folder/found[0].name)


def build_jp(args):
    """The Japanese kit from this checkout, and its player around the previous runtime."""
    from desktop import machine
    from jp import build_kit
    from native_release import pinned_bunker
    pin = read(ROOT/'release.lock.json')['jp']
    if digest(args.previous_kit) != pin['browserKit']['sha256']:
        raise SystemExit(f'{args.previous_kit} is not the kit that release.lock.json pins ({pin["browserKit"]["file"]})')
    check_runtime(args.runtime, pin['portable'])
    tools = machine(args.machine, ('unity_player', 'llvm', 'cxx', 'go', 'node'))
    work = args.out/'work-jp'
    work.mkdir(parents=True)
    _, previous = check_sources(pinned_bunker(work), adapter=True, window=True)     # build_kit makes GameAssembly.dll
    report = build_kit(tools, args.apk, args.master, work)
    windows = work/'site/windows-jp'
    count = check_kit(windows, args.previous_kit)
    exe = args.out/'Nier Reincarnation JP.exe'
    report['exe'] = {'sha256': player(tools['node'], work/'site', args.apk, args.master, exe, args.runtime),
                     'size': exe.stat().st_size}
    report['reused'] = previous
    (args.out/'build-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'Japanese player around the runtime of reincomp {previous} ({count} kit files compared): {report["exe"]["sha256"]}')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    jp = parser.add_subparsers(dest='command', required=True).add_parser('jp', help='the Japanese kit and player')
    jp.add_argument('--machine', type=Path, default=ROOT/'release/machine.json')
    for name, text in (('apk', 'Japanese 3.7.1 APK'), ('master', 'Japanese master data'),
                       ('previous-kit', "the previous release's Japanese browser kit"),
                       ('runtime', "the previous release's prepared Japanese runtime"), ('out', 'new folder')):
        jp.add_argument('--'+name, type=Path, required=True, help=text)
    build_jp(parser.parse_args())


if __name__ == '__main__':
    main()
