#!/usr/bin/env python3
"""Build the pinned libretro cores; no ROMs or proprietary BIOS are downloaded."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
from collect_core_notices import collect
from build_mupen_next import prepare_recipe as prepare_next_recipe

ROOT = Path(__file__).resolve().parents[1]


def run(args, cwd):
    print('+', ' '.join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), cwd=cwd, check=True)

def select_cores(manifest, target, private_prototype=False):
    if private_prototype and target != 'android':
        raise ValueError('Private prototype cores are available only for Android')
    return [core for core in manifest
            if target in core.get('platforms', ('native', 'android', 'tvos'))
            and (private_prototype or not core.get('private_prototype', False))]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--platform', choices=['native', 'android', 'tvos'], default='native')
    parser.add_argument('--ndk', type=Path)
    parser.add_argument('--abi', choices=['arm64-v8a', 'armeabi-v7a'], default='arm64-v8a',
                        help='Android ABI (default: arm64-v8a); use separate build/output directories per ABI')
    parser.add_argument('--api', default='26')
    parser.add_argument('--jobs', default='4')
    parser.add_argument('--only', nargs='*')
    parser.add_argument('--include-private-prototype-cores', action='store_true',
                        help='Local Android testing only; this combination is not cleared for distribution')
    args = parser.parse_args()
    args.build_dir = args.build_dir.resolve()
    args.output_dir = args.output_dir.resolve()
    android = args.platform == 'android'
    tvos = args.platform == 'tvos'
    mac = platform.system() == 'Darwin' and not android and not tvos
    arch = ('arm64' if args.abi == 'arm64-v8a' else 'arm') if android else 'arm64' if tvos else platform.machine()
    ext = '.dylib' if mac or tvos else '.so'
    cmake_flags = ['-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_POLICY_VERSION_MINIMUM=3.10']
    if android:
        if not args.ndk:
            parser.error('--ndk is required for Android')
        host = 'darwin-x86_64' if platform.system() == 'Darwin' else 'linux-x86_64'
        toolbin = args.ndk / 'toolchains/llvm/prebuilt' / host / 'bin'
        triple = 'aarch64-linux-android' if args.abi == 'arm64-v8a' else 'armv7a-linux-androideabi'
        cc = str(toolbin / f'{triple}{args.api}-clang')
        cxx = str(toolbin / f'{triple}{args.api}-clang++')
        cmake_flags += [f'-DCMAKE_TOOLCHAIN_FILE={args.ndk}/build/cmake/android.toolchain.cmake',
                        f'-DANDROID_ABI={args.abi}', f'-DANDROID_PLATFORM=android-{args.api}',
                        '-DANDROID_STL=c++_shared']
    elif tvos:
        sdk = subprocess.check_output(['xcrun', '--sdk', 'appletvos', '--show-sdk-path'], text=True).strip()
        cc = subprocess.check_output(['xcrun', '--sdk', 'appletvos', '--find', 'clang'], text=True).strip()
        cxx = subprocess.check_output(['xcrun', '--sdk', 'appletvos', '--find', 'clang++'], text=True).strip()
    else:
        cc, cxx = ('clang' , 'clang++') if mac else ('cc', 'c++')
        if mac:
            cmake_flags += [f'-DCMAKE_OSX_ARCHITECTURES={arch}']
    full_manifest = json.loads((ROOT / 'cmake/cores.json').read_text())
    try:
        manifest = select_cores(full_manifest, args.platform, args.include_private_prototype_cores)
    except ValueError as error:
        parser.error(str(error))
    if args.only and set(args.only) - {core['id'] for core in manifest}:
        parser.error('Requested core is not enabled for this platform/build')
    compatible = {'GPL-2.0-only', 'GPL-2.0-or-later', 'MPL-2.0', 'MIT', 'ISC', 'BSD-2-Clause', 'BSD-3-Clause', 'Zlib'}
    for component in manifest:
        if component.get('private_prototype'):
            if component['id'] != 'clownmdemu' or component['license'] != 'AGPL-3.0-or-later':
                raise RuntimeError('Unreviewed private prototype core')
        elif component.get('license') not in compatible:
            raise RuntimeError(f"Core {component['id']} is not approved for this build")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for core in full_manifest:
        if core not in manifest:
            (args.output_dir / (('lib' if android else '') + core['library'] + ext)).unlink(missing_ok=True)
            shutil.rmtree(args.output_dir / 'licenses' / core['id'], ignore_errors=True)
    for removed in ('swanstation_libretro', 'bsnes2014_performance_libretro', 'blastem_libretro',
                    'mednafen_snes_libretro', 'parallel_n64_libretro'):
        for suffix in ('.dylib', '.so'):
            (args.output_dir / (('lib' if android else '') + removed + suffix)).unlink(missing_ok=True)
    for removed in ('swanstation', 'bsnes2014', 'blastem', 'mednafen_bsnes', 'parallel-n64'):
        shutil.rmtree(args.output_dir / 'licenses' / removed, ignore_errors=True)
    for core in manifest:
        name = core['id']
        if args.only and name not in args.only:
            continue
        if tvos and name not in ('mednafen_psx', 'pcsx_rearmed', 'ares_md', 'mupen64plus_next'):
            continue
        # A separate source tree per target prevents make reusing host objects
        # for Android (these upstream makefiles build in their source trees).
        prefix = ('android-' if args.abi == 'arm64-v8a' else 'android-armv7-') if android else 'tvos-' if tvos else ''
        source = ROOT / '.deps/cores' / (prefix + name)
        if name in ('ares_md', 'clownmdemu'):  # CMake builds entirely out of tree.
            source = ROOT / '.deps/cores' / name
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
        if name != 'ares_md' and (source / '.gitmodules').exists():
            run(['git', 'submodule', 'update', '--init', '--recursive', '--depth=1'], source)
        build = args.build_dir / name
        destination = args.output_dir / (('lib' if android else '') + core['library'] + ext)
        stamp = build / '.retroblast-built.json'
        signature = dict(revision=core['revision'], platform=args.platform, architecture=arch,
                         compiler=cc, api=args.api if android else '', recipe=5 if name == 'mednafen_psx' else 2 if name == 'supafaust' else 1 if name in ('mgba', 'pcsx_rearmed') else 2)
        if name == 'ares_md':
            bridge = ROOT / 'cores/ares-md'
            signature['bridge'] = hashlib.sha256(b''.join(
                path.read_bytes() for path in sorted(bridge.iterdir()) if path.suffix in ('.cpp', '.hpp', '.txt')
            )).hexdigest()
        if name == 'mupen64plus_next':
            signature['recipe'] = hashlib.sha256((ROOT / 'scripts/build_mupen_next.py').read_bytes() +
                                                 Path(__file__).read_bytes()).hexdigest()
        if destination.exists() and stamp.exists() and json.loads(stamp.read_text()) == signature:
            print(f'{name}: pinned build is current', flush=True)
            continue
        make = ['make', f'-j{args.jobs}', f'CC={cc}', f'CXX={cxx}']
        common = [f'platform={"osx" if mac else "unix"}', f'ARCH={arch}', f'arch={"arm" if arch in ("arm", "arm64", "aarch64") else "intel"}']
        if mac:
            common += [f'ARCHFLAGS=-arch {arch}']
        if tvos:
            common = ['platform=tvos-arm64', 'ARCH=arm64', 'arch=arm', f'IOSSDK={sdk}',
                      f'CC={cc} -arch arm64 -isysroot {sdk}', f'CXX={cxx} -arch arm64 -isysroot {sdk}']
        if name == 'mupen64plus_next':
            recipe = prepare_next_recipe(source, build)
            flags = ['-f', str(recipe), 'HAVE_PARALLEL_RSP=0', 'HAVE_PARALLEL_RDP=0',
                     'HAVE_THR_AL=1', 'LLE=1', 'SYSTEM_ZLIB=1', 'HAVE_NEON=0',
                     'EGL=0', 'EGL_LIB=', 'WITH_DYNAREC=' if mac or tvos else
                     f'WITH_DYNAREC={"aarch64" if arch in ("arm64", "aarch64") else arch}']
            if android:
                # The Unix recipe uses current NDK compilers for either ARM ABI.
                cpu_flags = '-DANDROID' + (' -DARM -marm -mfpu=neon' if arch == 'arm' else '')
                flags += ['GLES3=1', 'GL_LIB=-lGLESv3', f'CPUFLAGS={cpu_flags}',
                          'LDFLAGS=-shared -Wl,--version-script=./libretro/link.T -Wl,--no-undefined -pthread -ldl -lm -lz -llog -lEGL -Wl,-z,max-page-size=16384']
            elif not mac and not tvos:
                flags += ['GLES3=1', 'GL_LIB=-lGLESv2 -lEGL']
            if tvos:
                common = ['platform=tvos-arm64', 'ARCH=arm64', f'TVOSSDK={sdk}',
                          f'CC={cc} -arch arm64 -isysroot {sdk}', f'CXX={cxx} -arch arm64 -isysroot {sdk}']
            run([*make, *common, *flags, 'clean'], source)
            run([*make, *common, *flags], source)
            binary = source / (core['library'] + ('_tvos.dylib' if tvos else ext))
        elif name == 'ares_md':
            flags = [*cmake_flags, f'-DARES_SOURCE={source}']
            if tvos:
                flags += ['-DCMAKE_SYSTEM_NAME=tvOS', '-DCMAKE_OSX_SYSROOT=appletvos',
                          '-DCMAKE_OSX_ARCHITECTURES=arm64', '-DCMAKE_OSX_DEPLOYMENT_TARGET=16.0']
            run(['cmake', '-S', bridge, '-B', build, *flags], ROOT)
            run(['cmake', '--build', build, '--parallel', args.jobs], ROOT)
            binary = build / (core['library'] + ext)
        elif name == 'clownmdemu':
            run(['cmake', '-S', source, '-B', build, *cmake_flags, '-DBUILD_SHARED_LIBS=ON'], ROOT)
            run(['cmake', '--build', build, '--parallel', args.jobs], ROOT)
            binary = build / (core['library'] + ext)
        elif name == 'mgba':
            flags = cmake_flags + ['-DBUILD_LIBRETRO=ON', '-DSKIP_LIBRARY=ON']
            for setting in ('BUILD_QT', 'BUILD_SDL', 'BUILD_GL', 'BUILD_GLES2', 'BUILD_GLES3',
                            'USE_FFMPEG', 'USE_LIBZIP', 'USE_MINIZIP', 'USE_SQLITE3', 'USE_ELF',
                            'USE_LUA', 'USE_JSON_C', 'USE_FREETYPE', 'USE_LZMA', 'USE_DISCORD_RPC',
                            'BUILD_TEST', 'BUILD_SUITE', 'USE_PNG', 'ENABLE_SCRIPTING'):
                flags += [f'-D{setting}=OFF']
            run(['cmake', '-S', source, '-B', build, *flags], ROOT)
            run(['cmake', '--build', build, '--target', 'mgba_libretro', '--parallel', args.jobs], ROOT)
            binary = build / (core['library'] + ext)
        elif name in ('mednafen_psx', 'pcsx_rearmed', 'supafaust'):
            flags = []
            if name == 'mednafen_psx':
                # Exclude the complete optional PBP unit: its component license
                # requires GPLv3. Generate build recipes; do not alter core C code.
                build.mkdir(parents=True, exist_ok=True)
                common_file = build / 'Makefile.common.gpl2'
                compatibility = build / 'pbp_disabled.c'
                compatibility.write_text('/* PBP is excluded from this build. */\nint PBP_DiscCount = 0;\n')
                common_file.write_text((source / 'Makefile.common').read_text()
                    .replace('FLAGS += -DHAVE_PBP', '')
                    .replace('$(CDROM_DIR)/CDAccess_PBP.c', str(compatibility)))
                recipe = build / 'Makefile.gpl2'
                recipe.write_text((source / 'Makefile').read_text()
                    .replace('include Makefile.common', f'include {common_file}'))
                flags += ['-f', str(recipe)]
                if not stamp.exists() or json.loads(stamp.read_text()).get('recipe') != 5:
                    run([*make, *common, '-f', str(recipe), 'HAVE_LIGHTREC=0', 'clean'], source)
                flags += ['HAVE_OPENGL=0' , 'HAVE_VULKAN=0', 'HAVE_LIGHTREC=0', 'HAVE_CHD=1']
            elif name == 'pcsx_rearmed':
                flags += ['-f', 'Makefile.libretro', 'DYNAREC=0', 'HAVE_CHD=1', 'HAVE_PHYSICAL_CDROM=0']
            if name == 'supafaust' and mac:
                build.mkdir(parents=True, exist_ok=True)
                compatibility = build / 'darwin_config.hpp'
                compatibility.write_text('#include "' + str(source / 'mednafen/types.h') + '"\n#undef HAVE_SEM_TIMEDWAIT\n')
                flags += ['EXTRA_INCLUDES=-include ' + str(compatibility)]
            if name == 'supafaust' and android:
                # Current Android exposes the standard timed wait on condvars
                # initialized with CLOCK_MONOTONIC, not the old _np symbol.
                flags += ['EXTRA_INCLUDES=-DANDROID=1 -Dpthread_cond_timedwait_monotonic_np=pthread_cond_timedwait']
            if android:
                flags += ['LDFLAGS=-shared -pthread -ldl -lm -lz', 'LIBPTHREAD=-pthread']
            run([*make, *common, *flags], source)
            binary = source / (core['library'] + ('_tvos.dylib' if tvos else ext))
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
        # Replace the inode rather than overwriting a dylib mapped by a running
        # emulator. macOS caches code-signature pages for that inode.
        staged = destination.with_name(destination.name + '.staged')
        shutil.copy2(binary, staged)
        os.replace(staged, destination)
        if tvos:
            import plistlib
            framework = args.output_dir / (core['library'] + '.framework')
            framework.mkdir(parents=True, exist_ok=True)
            executable = framework / core['library']
            shutil.copy2(binary, executable)
            run(['install_name_tool', '-id', '@rpath/' + framework.name + '/' + executable.name, executable], ROOT)
            (framework / 'Info.plist').write_bytes(plistlib.dumps(dict(
                CFBundleExecutable=executable.name, CFBundleIdentifier='com.retroblast.core.' + name.replace('_', '-'),
                CFBundleName=executable.name, CFBundlePackageType='FMWK', CFBundleShortVersionString='1.0',
                CFBundleVersion='1', CFBundleSupportedPlatforms=['AppleTVOS'], MinimumOSVersion='16.0')))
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
    shutil.copytree(ROOT / 'licenses', args.output_dir / 'licenses', dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('swanstation', 'bsnes2014', 'blastem', 'mednafen_bsnes', 'parallel-n64'))
    for filename in ('LICENSE', 'NOTICE'):
        shutil.copy2(ROOT / filename, args.output_dir / 'licenses' / filename)
    shutil.copy2(ROOT / 'docs/LICENSES.md', args.output_dir / 'licenses' / 'REDISTRIBUTION.md')
    shutil.copy2(ROOT / 'docs/GPLV2-MIGRATION.md', args.output_dir / 'licenses' / 'GPLV2-MIGRATION.md')
    (args.output_dir / 'cores.json').write_text(json.dumps(manifest, indent=2) + '\n')


if __name__ == '__main__':
    main()
