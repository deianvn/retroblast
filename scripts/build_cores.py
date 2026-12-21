#!/usr/bin/env python3
"""Build the pinned libretro cores; no ROMs or proprietary BIOS are downloaded."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
from collect_core_notices import collect

ROOT = Path(__file__).resolve().parents[1]


def run(args, cwd):
    print('+', ' '.join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), cwd=cwd, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--platform', choices=['native', 'android'], default='native')
    parser.add_argument('--ndk', type=Path)
    parser.add_argument('--api', default='26')
    parser.add_argument('--jobs', default='4')
    parser.add_argument('--only', nargs='*')
    args = parser.parse_args()
    args.build_dir = args.build_dir.resolve()
    args.output_dir = args.output_dir.resolve()
    android = args.platform == 'android'
    mac = platform.system() == 'Darwin' and not android
    arch = 'arm64' if android else platform.machine()
    ext = '.dylib' if mac else '.so'
    cmake_flags = ['-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_POLICY_VERSION_MINIMUM=3.10']
    if android:
        if not args.ndk:
            parser.error('--ndk is required for Android (arm64-v8a)')
        host = 'darwin-x86_64' if platform.system() == 'Darwin' else 'linux-x86_64'
        toolbin = args.ndk / 'toolchains/llvm/prebuilt' / host / 'bin'
        cc = str(toolbin / f'aarch64-linux-android{args.api}-clang')
        cxx = str(toolbin / f'aarch64-linux-android{args.api}-clang++')
        cmake_flags += [f'-DCMAKE_TOOLCHAIN_FILE={args.ndk}/build/cmake/android.toolchain.cmake',
                        '-DANDROID_ABI=arm64-v8a', f'-DANDROID_PLATFORM=android-{args.api}',
                        '-DANDROID_STL=c++_shared']
    else:
        cc, cxx = ('clang', 'clang++') if mac else ('cc', 'c++')
        if mac:
            cmake_flags += [f'-DCMAKE_OSX_ARCHITECTURES={arch}']
    manifest = json.loads((ROOT / 'cmake/cores.json').read_text())
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for core in manifest:
        name = core['id']
        if args.only and name not in args.only:
            continue
        # A separate source tree per target prevents make reusing host objects
        # for Android (these upstream makefiles build in their source trees).
        source = ROOT / '.deps/cores' / (('android-' if android else '') + name)
        if not (source / '.git').exists():
            source.parent.mkdir(parents=True, exist_ok=True)
            run(['git', 'init', source], ROOT)
            run(['git', 'remote', 'add', 'origin', core['repository']], source)
        revision_probe = subprocess.run(['git', 'rev-parse', '--verify', 'HEAD'], cwd=source, text=True, capture_output=True)
        revision = revision_probe.stdout.strip() if revision_probe.returncode == 0 else ''
        if revision != core['revision']:
            # Never discard changes in a developer's existing cache checkout.
            dirty = subprocess.check_output(['git', 'status', '--porcelain', '--untracked-files=no'], cwd=source, text=True)
            if dirty:
                raise RuntimeError(f'{source} has local edits; refusing to replace them')
            run(['git', 'fetch', '--depth=1', 'origin', core['revision']], source)
            run(['git', 'checkout', '--detach', core['revision']], source)
        if (source / '.gitmodules').exists():
            run(['git', 'submodule', 'update', '--init', '--recursive', '--depth=1'], source)
        build = args.build_dir / name
        destination = args.output_dir / (('lib' if android else '') + core['library'] + ext)
        stamp = build / '.retroblast-built.json'
        signature = dict(revision=core['revision'], platform=args.platform, architecture=arch,
                         compiler=cc, api=args.api if android else '', recipe=2 if name in ('swanstation', 'parallel-n64') else 1)
        if destination.exists() and stamp.exists() and json.loads(stamp.read_text()) == signature:
            print(f'{name}: pinned build is current', flush=True)
            continue
        make = ['make', f'-j{args.jobs}', f'CC={cc}', f'CXX={cxx}']
        common = [f'platform={"osx" if mac else "unix"}', f'ARCH={arch}', f'arch={"arm" if arch in ("arm64", "aarch64") else "intel"}']
        if mac:
            common += [f'ARCHFLAGS=-arch {arch}']
        if name in ('mgba', 'swanstation'):
            flags = cmake_flags[:]
            if name == 'swanstation':
                # Virtual disc paths must fall back to frontend VFS on desktop
                # as well as Android; they are intentionally ordinary absolute paths.
                flags.append('-DCMAKE_C_FLAGS=-DVFS_HYBRID_SANDBOXED=1')
            if name == 'mgba':
                flags += ['-DBUILD_LIBRETRO=ON', '-DSKIP_LIBRARY=ON']
                for setting in ('BUILD_QT', 'BUILD_SDL', 'BUILD_GL', 'BUILD_GLES2', 'BUILD_GLES3',
                                'USE_FFMPEG', 'USE_LIBZIP', 'USE_MINIZIP', 'USE_SQLITE3', 'USE_ELF',
                                'USE_LUA', 'USE_JSON_C', 'USE_FREETYPE', 'USE_LZMA', 'USE_DISCORD_RPC',
                                'BUILD_TEST', 'BUILD_SUITE', 'USE_PNG', 'ENABLE_SCRIPTING'):
                    flags += [f'-D{setting}=OFF']
            run(['cmake', '-S', source, '-B', build, *flags], ROOT)
            target = 'mgba_libretro' if name == 'mgba' else 'swanstation_libretro'
            run(['cmake', '--build', build, '--target', target, '--parallel', args.jobs], ROOT)
            binary = build / (core['library'] + ext)
            if android and name == 'swanstation':
                binary = build / 'swanstation_libretro_android.so'
        elif name == 'blastem':
            if android and not stamp.exists():
                run(['make', 'clean', 'OS=Linux', f'CPU={arch}', 'NOLTO=1'], source)
                # Generated goto dispatch creates a single enormous function.
                # Function dispatch keeps Android Clang compilation bounded.
                for generated in ('z80.c', 'z80.h'):
                    (source / generated).unlink(missing_ok=True)
            binary = source / ('libblastem' + ext)
            flags = ['HOST_ZLIB=1', 'LDFLAGS=-lm -lz', f'OS={"Darwin" if mac else "Linux"}', f'CPU={arch}']
            if android:
                flags += ['NOLTO=1', 'Z80_DISPATCH=call']
            run([*make, binary.name, *flags], source)
        elif name == 'bsnes2014':
            run([*make, *common, 'PROFILE=performance'], source)
            binary = source / (core['library'] + ext)
        else:
            dynarec = 'aarch64' if arch in ('arm64', 'aarch64') else 'x86_64' if arch in ('x86_64', 'amd64') else ''
            flags = ['HAVE_OPENGL=0', 'HAVE_GLIDE64=0', 'HAVE_GLIDEN64=0', 'HAVE_GLN64=0',
                     'HAVE_RICE=0', 'HAVE_PARALLEL=0', 'HAVE_PARALLEL_RSP=0', f'WITH_DYNAREC={dynarec}']
            if android:
                # glsm's software stub still needs GLES type declarations on Android.
                flags += ['CPPFLAGS=-DHAVE_OPENGLES2',
                          'LDFLAGS=-shared -Wl,--version-script=./libretro/link.T -Wl,--no-undefined -pthread -ldl -lm']
            run([*make, *common, *flags], source)
            binary = source / (core['library'] + ext)
        destination = args.output_dir / (('lib' if android else '') + core['library'] + ext)
        shutil.copy2(binary, destination)
        build.mkdir(parents=True, exist_ok=True)
        stamp.write_text(json.dumps(signature, sort_keys=True) + '\n')
        # Keep corresponding license texts and pinned source locations with binaries.
        notices = args.output_dir / 'licenses' / name
        notices.mkdir(parents=True, exist_ok=True)
        collect(source, notices)
        (notices / 'SOURCE.json').write_text(json.dumps(core, indent=2) + '\n')
        for pattern in ('COPYING*', 'LICENSE*', 'LICENCE*'):
            for license_file in source.glob(pattern):
                if license_file.is_file():
                    shutil.copy2(license_file, notices / license_file.name)
        if name == 'swanstation':
            shutil.copy2(source / 'dep/openbios/LICENSE.txt', notices / 'OpenBIOS-LICENSE.txt')
    shutil.copytree(ROOT / 'licenses', args.output_dir / 'licenses', dirs_exist_ok=True)
    for filename in ('LICENSE', 'NOTICE'):
        shutil.copy2(ROOT / filename, args.output_dir / 'licenses' / filename)
    shutil.copy2(ROOT / 'docs/LICENSES.md', args.output_dir / 'licenses' / 'REDISTRIBUTION.md')
    (args.output_dir / 'cores.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    main()
