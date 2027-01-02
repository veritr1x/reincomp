"""Tests for release/reuse.py: when the previous release's game code may be used again."""
import gzip
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import reuse  # noqa: E402


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Folder(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.tmp = Path(folder.name)

    def put(self, name, data=b''):
        path = self.tmp/name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else json.dumps(data).encode())
        return path


class Sources(Folder):
    def git(self, *args):
        subprocess.run(['git', '-C', str(self.tmp), '-c', 'user.name=Test', '-c', 'user.email=test@example.test',
                        '-c', 'commit.gpgsign=false', '-c', 'core.autocrlf=false', *args], check=True, capture_output=True)

    def changed(self):
        return reuse.changed_sources(self.tmp, 'v1.0.0', reuse.OUTSIDE['reincomp'])

    def test_any_possible_source_of_the_game_code_counts_even_before_it_is_committed(self):
        for name in ('launcher/main.go', 'docs/a.md', 'host/game.cpp', 'player/native/gc.h', 'moved/old.h'):
            self.put(name, name.encode())
        self.git('init', '-q')
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'one')
        self.git('tag', 'v1.0.0')
        self.put('launcher/main.go', b'new')
        self.put('player/linux/tests/check.py', b'new')
        self.put('CHANGELOG.md', b'new')
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'outside')
        self.assertEqual(self.changed(), [])
        self.put('host/game.cpp', b'not committed')
        self.assertEqual(self.changed(), ['host/game.cpp'])
        self.put('new_folder/file.c', b'new')
        (self.tmp/'docs/old.h').write_bytes((self.tmp/'moved/old.h').read_bytes())
        (self.tmp/'moved/old.h').unlink()
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'inside')
        self.assertEqual(self.changed(), ['host/game.cpp', 'moved/old.h', 'new_folder/file.c'])
        with self.assertRaisesRegex(SystemExit, 'v0.9.0'):
            reuse.changed_sources(self.tmp, 'v0.9.0', ())

    def test_sources_of_the_game_code_are_never_listed_as_outside(self):
        def inside(repository, name):
            return not any(reuse.fnmatchcase(name, pattern) for pattern in reuse.OUTSIDE[repository])
        for name in ('host/game_bootstrap.cpp', 'runtime/a.cpp', 'game/heads-il2cpp.txt', 'game/regions.json',
                     'recompiler/native/compile.mjs', 'recompiler/native/profile-global.json', 'recompiler/web/translate.mjs',
                     'recompiler/lift_all.py', 'player/native/engine-calls.cpp', 'player/native/fsr31.cpp', 'build/build.py',
                     'player/linux/build_game_assembly.py', 'player/linux/native_gc.cpp', 'player/native/battle-programs.h',
                     'player/linux/upscalers.py', 'player/linux/bunker_window/window.c',
                     'third_party/dlss/LICENSE.txt'):
            self.assertTrue(inside('reincomp', name), name)
        for name in ('player/linux/shader-builder.cpp', 'player/native/shader-build.h', 'player/native/shader-build-windows.h',
                     'player/native/shader-draw.h', 'player/native/program-source.h', 'player/native/player-entry.cpp',
                     'player/native/shared-folders.h'):
            self.assertFalse(inside('reincomp', name), name)
        # Only the two programs that every release builds may use them.
        users = {path.name for path in (reuse.ROOT/'player').glob('*/*') if path.suffix in ('.h', '.cpp', '.c', '.inc') and
                 any(f'{name}.h"' in path.read_text(encoding='utf-8')
                     for name in ('shader-build', 'shader-build-windows', 'shader-draw', 'program-source', 'shared-folders'))}
        self.assertEqual(users, {'shader-build.h', 'shader-build-windows.h', 'player-entry.cpp', 'shader-builder.cpp'})
        for name in ('native/display_patch.c', 'field_vm/src/lib.rs', 'android/tools/game_patch.py', 'scripts/flat_native.py',
                     'android/summon-search.json', 'patches/110-lunar-tear-guerrilla.patch'):
            self.assertTrue(inside('bunker', name), name)
        # The list of files of the APK's library names every new one, and the desktop players have their own list.
        self.assertFalse(inside('bunker', 'android/tools/build_native.sh'))

    def test_the_message_names_each_changed_source(self):
        with patch.object(reuse, 'previous_release', return_value=('2.0.0', '1.0.0')), \
                patch.object(reuse, 'changed_sources', side_effect=lambda checkout, tag, outside: [tag]):
            with self.assertRaisesRegex(SystemExit, r'(?s)since reincomp 1\.0\.0.*bunker/v2\.0\.0.*reincomp/v1\.0\.0'):
                reuse.check_sources(self.tmp)

    def test_sources_of_gameassembly_may_change_only_when_it_is_built_again(self):
        def check(changed, **options):
            def differ(checkout, tag, outside):
                return [n for n in changed.get(tag, ()) if not any(reuse.fnmatchcase(n, pattern) for pattern in outside)]
            with patch.object(reuse, 'previous_release', return_value=('2.0.0', '1.0.0')), \
                    patch.object(reuse, 'changed_sources', side_effect=differ):
                return reuse.check_sources(self.tmp, **options)
        own = {'v2.0.0': ['native/ui/story_hud.c', 'native/ui/story_voice.h', 'native/battle/battle_mods.c',
                          'native/input/controller_actions.c', 'native/input/control_bindings.h'],
               'v1.0.0': ['player/linux/CMakeLists.txt', 'player/native/compile_player.py', 'host/real_time_camera.h',
                          'player/native/battle-mouse.h']}
        self.assertEqual(check(own, adapter=True), ('2.0.0', '1.0.0'))
        with self.assertRaisesRegex(SystemExit, 'story_hud'):
            check(own)
        # The Linux window is built apart, and one file is part of both.
        window, both = {'v1.0.0': ['player/linux/bunker_window/game.c', 'player/linux/bundle_webkit.py']}, {'v1.0.0': ['player/native/pointer-aside.h']}
        self.assertEqual(check(window, window=True), ('2.0.0', '1.0.0'))
        self.assertEqual(check({**own, **both}, adapter=True, window=True), ('2.0.0', '1.0.0'))
        for changed, options in ((window, {'adapter': True}), (both, {'adapter': True}), (both, {'window': True}), (own, {'window': True})):
            with self.assertRaises(SystemExit):
                check(changed, **options)
        for tag, name in (('v2.0.0', 'native/ui/in_game_filter.h'), ('v2.0.0', 'native/input/text_buffer.c'),
                          ('v1.0.0', 'player/linux/bunker_window/window.c'), ('v1.0.0', 'player/linux/upscaler.cpp'),
                          ('v1.0.0', 'host/game_bootstrap.cpp'), ('v1.0.0', 'game/patches.json')):
            with self.assertRaisesRegex(SystemExit, name):
                check({tag: [name]}, adapter=True)


class Windows(Folder):
    def kits(self, before, after):
        with ZipFile(self.tmp/'before.zip', 'w') as z:
            z.writestr('kit.json', json.dumps({'files': before}))
        self.put('kit/kit.json', {'files': after})
        return reuse.check_kit(self.tmp/'kit', self.tmp/'before.zip')

    def test_only_files_around_the_runtime_may_differ(self):
        kit = {'link/host-a.o': '1', 'link/runtime-link.json': '2', 'game-plan.json': '3', 'lift.wasm': '4', 'aarch64.bc': '5',
               'player.part01': '6', 'compiler.mjs': '7'}
        around = {**kit, 'player.part01': 'x', 'player.part02': 'x', 'compiler.mjs': 'x', 'compiler.common01': 'x'}
        self.assertEqual(self.kits(kit, around), len(kit))
        for name in ('link/host-a.o', 'link/runtime-link.json', 'game-plan.json', 'lift.wasm', 'aarch64.bc'):
            with self.assertRaisesRegex(SystemExit, name):
                self.kits(kit, {**kit, name: 'x'})
            with self.assertRaisesRegex(SystemExit, name):
                self.kits(kit, {k: v for k, v in kit.items() if k != name})
        with self.assertRaisesRegex(SystemExit, 'link/host-b.o'):
            self.kits(kit, {**kit, 'link/host-b.o': 'x'})

    def test_runtime_must_be_the_published_one(self):
        part = self.put('runtime.part001', b'code')
        info = {'sourceExeSHA256': 'e', 'parts': [{'size': 4, 'sha256': sha(b'code')}]}
        pin = {'sha256': 'e', 'runtimeManifestSHA256': reuse.digest(self.put('runtime.json', info))}
        self.assertEqual(reuse.check_runtime(self.tmp, pin), info)
        for wrong in ({**pin, 'sha256': 'f'}, {**pin, 'runtimeManifestSHA256': 'f'}):
            with self.assertRaises(SystemExit):
                reuse.check_runtime(self.tmp, wrong)
        part.write_bytes(b'cod3')
        with self.assertRaisesRegex(SystemExit, 'runtime.part001'):
            reuse.check_runtime(self.tmp, pin)

    @unittest.skipUnless(shutil.which('node'), 'needs Node.js')
    def test_the_exe_is_not_assembled_around_a_damaged_runtime(self):
        code = bytes(range(256)) * 20000            # more than one 4 MiB chunk
        chunks = [sha(code[at:at+(4 << 20)]) for at in range(0, len(code), 4 << 20)]
        packed = gzip.compress(code, 1)
        halves = packed[:1000], packed[1000:]
        for number, half in enumerate(halves, 1):
            self.put(f'runtime/runtime.part00{number}', half)
        self.put('game.apk')
        self.put('master')

        def run(**changes):
            info = {'size': len(code), 'chunks': chunks, 'parts': [{'size': len(h), 'sha256': sha(h)} for h in halves]}
            self.put('runtime/runtime.json', {**info, **changes})
            done = subprocess.run(['node', str(reuse.ROOT/'build/portable_prepared.mjs'), *(str(self.tmp/name) for name in
                                  ('site', 'game.apk', 'master', 'out.exe', 'runtime'))], capture_output=True, text=True)
            self.assertNotEqual(done.returncode, 0)
            return done.stderr
        self.assertIn('compiler.mjs', run())        # past the runtime's checks: this folder has no kit
        self.assertIn('does not match its checksums', run(chunks=chunks[::-1]))
        self.assertIn('Incomplete runtime', run(size=len(code) + 1))
        self.assertIn('Damaged runtime.part001', run(parts=[{'sha256': 'f'}] * 2))
        self.assertFalse((self.tmp/'out.exe').exists())


class Linux(Folder):
    FILES = ('GameAssembly.so', 'UnityPlayer.so', 'Reincarnation.x86_64', 'Reincarnation_Data/Native/grpc.so', 'bunker-window',
             'webkit/SOURCE', 'licenses/Remill-LICENSE', 'licenses/grpc/LICENSE', 'licenses/LICENSE.nvidia-dlss.txt',
             'licenses/LICENSE.fidelityfx-linux.txt', 'tools/Fsr31.so', 'tools/libffx_backend_vk_x64.so',
             'tools/libnvidia-ngx-dlss.so.1.2')
    REBUILT = ('launcher', 'bunker-server', 'pods/app/main.py', 'tools/web_launch.py', 'tools/archive-media',
               'tools/shader-builder', 'python/bin/python3')

    def setUp(self):
        super().setUp()
        self.archive = self.tmp/'reincomp-linux-x86_64-1.0.0.tar.gz'
        with tarfile.open(self.archive, 'w:gz') as tar:
            for name in (*self.FILES, *self.REBUILT):
                info = tarfile.TarInfo(name)
                info.size, info.mode = len(name), 0o755
                tar.addfile(info, io.BytesIO(name.encode()))
        self.put('release.lock.json', {'linuxRuntime': {'asset': self.archive.name, 'size': self.archive.stat().st_size,
                                                        'sha256': reuse.digest(self.archive)}})

    def test_takes_the_compiled_game_and_leaves_the_rebuilt_files(self):
        with patch.object(reuse, 'check_sources', return_value=('2.0.0', '1.0.0')):
            self.assertEqual(reuse.unpack_linux(self.archive, 'global', None, self.tmp/'old', self.tmp), ('2.0.0', '1.0.0'))
        found = {p.relative_to(self.tmp/'old').as_posix() for p in (self.tmp/'old').rglob('*') if p.is_file()}
        self.assertEqual(found, set(self.FILES))
        for folder in ('new/tools', 'new/licenses'):
            (self.tmp/folder).mkdir(parents=True)
        reuse.copy_graphics(self.tmp/'old', self.tmp/'new')
        self.assertEqual(len([p for p in (self.tmp/'new').rglob('*') if p.is_file()]), 5)
        (self.tmp/'old/tools/Fsr31.so').unlink()
        with self.assertRaisesRegex(SystemExit, 'Fsr31.so'):
            reuse.copy_graphics(self.tmp/'old', self.tmp/'new')

    def test_takes_a_new_game_library_with_the_rest_of_the_previous_release(self):
        new = self.put('built.so', b'new library')
        with patch.object(reuse, 'check_sources', return_value=('2.0.0', '1.0.0')) as check:
            reuse.unpack_linux(self.archive, 'global', None, self.tmp/'old', self.tmp, assembly=new)
            self.assertEqual(check.call_args.kwargs, {'adapter': True, 'window': False})
            reuse.unpack_linux(self.archive, 'global', None, self.tmp/'older', self.tmp)
            self.assertEqual(check.call_args.kwargs, {'adapter': False, 'window': False})
        self.assertEqual((self.tmp/'old/GameAssembly.so').read_bytes(), b'new library')
        self.assertEqual((self.tmp/'older/GameAssembly.so').read_bytes(), b'GameAssembly.so')
        self.assertEqual((self.tmp/'old/UnityPlayer.so').read_bytes(), b'UnityPlayer.so')
        self.assertTrue((self.tmp/'old/webkit/SOURCE').is_file())

    def test_leaves_the_previous_window_when_there_is_a_new_one(self):
        with patch.object(reuse, 'check_sources', return_value=('2.0.0', '1.0.0')) as check:
            reuse.unpack_linux(self.archive, 'global', None, self.tmp/'old', self.tmp, window=self.tmp/'window')
        self.assertEqual(check.call_args.kwargs, {'adapter': False, 'window': True})
        self.assertFalse((self.tmp/'old/webkit').exists() or (self.tmp/'old/bunker-window').exists())
        self.assertTrue((self.tmp/'old/GameAssembly.so').is_file())

    def test_refuses_another_archive_and_changed_sources(self):
        with patch.object(reuse, 'check_sources', side_effect=SystemExit('changed')):
            with self.assertRaisesRegex(SystemExit, 'changed'):
                reuse.unpack_linux(self.archive, 'global', None, self.tmp/'old', self.tmp)
        self.assertFalse((self.tmp/'old').exists())
        self.archive.write_bytes(self.archive.read_bytes() + b'x')
        with patch.object(reuse, 'check_sources') as check, self.assertRaisesRegex(SystemExit, 'pins'):
            reuse.unpack_linux(self.archive, 'global', None, self.tmp/'old', self.tmp)
        check.assert_not_called()


if __name__ == '__main__':
    unittest.main()
