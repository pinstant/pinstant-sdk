#!/usr/bin/env python3
"""Build the real engine with a deterministic desktop display/audio ABI sink."""
import argparse
import json
import os
import pathlib
import shlex
import shutil
import subprocess

PORT = pathlib.Path(__file__).resolve().parents[1]
SDK = PORT.parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('output', nargs='?', default=str(PORT / 'build/doomhost.exe'))
parser.add_argument('--sanitize', action='store_true')
args = parser.parse_args()
cc = shlex.split(os.environ.get('CC', 'clang' if shutil.which('clang') else 'cc'))
cfg = json.loads((PORT / 'pin.json').read_text())['build']
out = pathlib.Path(args.output).resolve(); out.parent.mkdir(parents=True, exist_ok=True)
flags = ['-std=gnu11', '-O1', '-g', '-w', '-DPINSTANT=1', '-D_CRT_SECURE_NO_WARNINGS', '-D_CRT_NONSTDC_NO_WARNINGS',
         *['-D' + d for d in cfg['defines']], '-fcommon', '-fno-strict-aliasing', '-fwrapv',
         '-include', str(PORT / 'host/host_fopen.h'), '-I' + str(PORT / 'host/inc'), '-I' + str(SDK / 'include'),
         *['-I' + str(PORT / i) for i in cfg['include'] if not i.endswith('compat')]]
if args.sanitize:
    flags += ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
sources = [str(PORT / s) for s in cfg['sources']]
sources += [str(PORT / 'host/pin_host.c'), str(PORT / 'host/audio_host.c'), str(SDK / 'runtime/libpin/audio.c')]
subprocess.run([*cc, *flags, *sources, '-o', str(out), *(['-luser32', '-ladvapi32'] if os.name == 'nt' else ['-lm'])], check=True)
print(out)
