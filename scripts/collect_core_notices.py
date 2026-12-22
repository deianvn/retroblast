#!/usr/bin/env python3
"""Preserve upstream license files and embedded source copyright notices."""
from pathlib import Path
import json
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def collect(source, destination):
    destination.mkdir(parents=True, exist_ok=True)
    command = ['git', '-C', str(source), 'ls-files']
    if not source.name.endswith('mupen64plus_next'):
        command.append('--recurse-submodules')
    filenames = subprocess.check_output(command, text=True).splitlines()
    notices = {}
    for filename in filenames:
        if source.name == 'ares_md' and not filename.startswith((
            'LICENSE', 'ares/ares/', 'ares/md/', 'libco/', 'nall/', 'thirdparty/qon/',
            'ares/component/audio/sn76489/', 'ares/component/audio/ym2612/',
            'ares/component/processor/m68000/', 'ares/component/processor/z80/',
            'ares/component/processor/sh2/', 'ares/component/processor/ssp1601/',
            'ares/component/eeprom/m24c/', 'thirdparty/sljit/'
        )):
            continue
        file = source / filename
        if not file.is_file():
            continue
        if file.name.lower().startswith(('license', 'licence', 'copying', 'copyright', 'notice', 'authors')):
            target = destination / filename
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(file, target)
        if file.suffix.lower() not in ('.c', '.h', '.cpp', '.hpp', '.cc', '.s'):
            continue
        with file.open('r', encoding='utf-8', errors='replace') as stream:
            header = stream.read(16384)
        for comment in re.findall(r'/\*.*?\*/', header, flags=re.DOTALL):
            if re.search(r'copyright', comment, re.IGNORECASE) and re.search(
                    r'licen[sc]e|redistribut|permission|free software|public domain', comment, re.IGNORECASE):
                notices.setdefault(comment, []).append(filename)
    output = ['Upstream notices extracted verbatim from source comments.\n'
              'These supplement, and do not replace, the upstream license files.\n']
    for notice, files in notices.items():
        output.append('\nFiles: ' + ', '.join(files) + '\n' + notice + '\n')
    (destination / 'SOURCE-NOTICES.txt').write_text(''.join(output), encoding='utf-8')


if __name__ == '__main__':
    collect(ROOT / 'third_party/libretro-fceumm', ROOT / 'licenses/fceumm')
    for core in json.loads((ROOT / 'cmake/cores.json').read_text()):
        collect(ROOT / '.deps/cores' / core['id'], ROOT / 'licenses' / core['id'])
