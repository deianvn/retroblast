import contextlib
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import build_cores


class BuildStarted(Exception):
    pass


class AndroidCoreBuildTests(unittest.TestCase):
    def test_private_core_requires_android_opt_in(self):
        manifest = [
            {'id': 'ares_md'},
            {'id': 'clownmdemu', 'platforms': ['android'], 'private_prototype': True},
        ]
        for target in ('native', 'android', 'tvos'):
            self.assertEqual([core['id'] for core in build_cores.select_cores(manifest, target)], ['ares_md'])
        self.assertEqual([core['id'] for core in build_cores.select_cores(manifest, 'android', True)],
                         ['ares_md', 'clownmdemu'])
        with self.assertRaises(ValueError):
            build_cores.select_cores(manifest, 'tvos', True)

    def build_command(self, abi, core):
        manifest = [{
            'id': core, 'repository': 'https://example.invalid/core.git',
            'revision': 'pinned', 'library': core + '_libretro', 'license': 'MIT',
        }, {
            'id': 'clownmdemu', 'library': 'clownmdemu_libretro',
            'license': 'AGPL-3.0-or-later', 'platforms': ['android'], 'private_prototype': True,
        }]
        commands = []
        self.removed_paths = []
        self.removed_notices = []

        def run(command, cwd):
            commands.append((list(map(str, command)), cwd))
            if command[0] in ('make', 'cmake'):
                raise BuildStarted()

        def read_text(path):
            return json.dumps(manifest) if path.name == 'cores.json' else '{}'

        with contextlib.ExitStack() as stack:
            stack.enter_context(patch.object(sys, 'argv', [
                'build_cores.py', '--platform', 'android', '--abi', abi,
                '--ndk', '/android/ndk', '--build-dir', 'build/test-cores/' + abi,
                '--output-dir', 'build/test-libs/' + abi,
            ]))
            for operation in ('mkdir',):
                stack.enter_context(patch.object(Path, operation))
            stack.enter_context(patch.object(Path, 'unlink', lambda path, **kwargs: self.removed_paths.append(path)))
            stack.enter_context(patch.object(Path, 'exists', return_value=True))
            stack.enter_context(patch.object(Path, 'read_text', read_text))
            stack.enter_context(patch.object(build_cores.shutil, 'rmtree',
                                            lambda path, **kwargs: self.removed_notices.append(path)))
            stack.enter_context(patch.object(build_cores.subprocess, 'run',
                                            return_value=type('Result', (), {
                                                'returncode': 0, 'stdout': 'pinned',
                                            })()))
            stack.enter_context(patch.object(build_cores, 'run', run))
            with self.assertRaises(BuildStarted):
                build_cores.main()
        return commands[-1]

    def test_ordinary_build_removes_staged_private_core(self):
        self.build_command('armeabi-v7a', 'mgba')
        self.assertTrue(any(path.name == 'libclownmdemu_libretro.so' for path in self.removed_paths))
        self.assertTrue(any(path.name == 'clownmdemu' for path in self.removed_notices))

    def test_make_uses_matching_compiler_and_separate_source_cache(self):
        for abi, triple, arch, source in (
            ('arm64-v8a', 'aarch64-linux-android', 'arm64', 'android-pcsx_rearmed'),
            ('armeabi-v7a', 'armv7a-linux-androideabi', 'arm', 'android-armv7-pcsx_rearmed'),
        ):
            with self.subTest(abi=abi):
                command, cwd = self.build_command(abi, 'pcsx_rearmed')
                self.assertIn(f'ARCH={arch}', command)
                self.assertIn('arch=arm', command)
                self.assertTrue(any(argument.endswith(f'/{triple}26-clang')
                                    and argument.startswith('CC=') for argument in command))
                self.assertEqual(cwd.name, source)

    def test_cmake_receives_selected_abi(self):
        for abi in ('arm64-v8a', 'armeabi-v7a'):
            with self.subTest(abi=abi):
                command, _ = self.build_command(abi, 'mgba')
                self.assertIn(f'-DANDROID_ABI={abi}', command)
                self.assertIn('-DANDROID_PLATFORM=android-26', command)
                self.assertIn('-DANDROID_STL=c++_shared', command)


if __name__ == '__main__':
    unittest.main()
