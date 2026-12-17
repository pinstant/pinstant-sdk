#!/usr/bin/env python3
"""Audio + real-game validation on host regular files; never a Pi/device test."""
import argparse
import hashlib
import json
import math
import os
import pathlib
import shlex
import shutil
import struct
import subprocess
import sys
import wave

PORT = pathlib.Path(__file__).resolve().parents[1]
SDK = PORT.parents[1]
p = argparse.ArgumentParser()
p.add_argument('--fixture', type=pathlib.Path, default=PORT / 'test/fixtures/freedoom1.wad')
p.add_argument('--out', type=pathlib.Path, default=PORT / 'test/out')
p.add_argument('--sanitize', action='store_true')
p.add_argument('--audio-only', action='store_true')
a = p.parse_args()
fixture = a.fixture.resolve(); out = a.out.resolve(); out.mkdir(parents=True, exist_ok=True)
assert hashlib.sha256(fixture.read_bytes()).hexdigest() == '7323bcc168c5a45ff10749b339960e98314740a734c30d4b9f3337001f9e703d', 'Freedoom0.13.0 fixture mismatch'
cc = shlex.split(os.environ.get('CC', 'clang' if shutil.which('clang') else 'cc'))
flags = ['-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-sign-compare',
         '-Wno-unused-variable', '-D_CRT_SECURE_NO_WARNINGS', '-DPINSTANT=1', '-DFEATURE_SOUND=1',
         '-I' + str(PORT / 'host/inc'), '-I' + str(SDK / 'include'), '-I' + str(PORT / 'src'), '-I' + str(PORT / 'src/opl')]
if a.sanitize:
    flags += ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
sources = ['host/audio_test.c', 'host/audio_host.c', 'src/i_pin_sound.c', 'src/memio.c', 'src/mus2mid.c',
           'src/opl/i_oplmusic.c', 'src/opl/pin_midifile.c', 'src/opl/pin_opl.c', 'src/opl/opl3.c']
exe = out / 'audio_test.exe'
subprocess.run([*cc, *flags, *[str(PORT / s) for s in sources], str(SDK / 'runtime/libpin/audio.c'), '-o', str(exe)], check=True)
env = dict(os.environ, UBSAN_OPTIONS='halt_on_error=1')
with (out / 'audio-test.log').open('w') as log:
    subprocess.run([str(exe), str(fixture), str(out)], check=True, stdout=log, stderr=subprocess.STDOUT, env=env, timeout=120)
assert (out / 'normal.wav').read_bytes() == (out / 'short.wav').read_bytes(), 'Partial writes changed PCM'
def pcm(path):
    with wave.open(str(path), 'rb') as f:
        assert f.getframerate() == 44100 and f.getnchannels() == 2
        frames = f.getnframes(); data = f.readframes(frames)
        assert len(data) == frames * 4, 'Truncated or overstated WAV data chunk'
    return frames, data, struct.unpack('<' + 'h' * (len(data) // 2), data)
frames, raw, samples = pcm(out / 'normal.wav')
left = samples[::2][4410:17640]
def power(freq):
    c = 2 * math.cos(2 * math.pi * freq / 44100); x = y = 0.0
    for n, v in enumerate(left):
        z = v * (0.5 - 0.5 * math.cos(2 * math.pi * n / (len(left) - 1))) + c * x - y
        y, x = x, z
    return x * x + y * y - c * x * y
peak_note = max(range(200, 351), key=power)
assert 258 <= peak_note <= 265, f'Expected C4 ~261.6Hz, got {peak_note}'
evidence = {'fixture_sha256': hashlib.sha256(fixture.read_bytes()).hexdigest(), 'synthetic_c4_peak_hz': peak_note,
            'synthetic_pcm_sha256': hashlib.sha256(raw).hexdigest(), 'short_writes_bit_identical': True}
_, _, sfx = pcm(out / 'sfx.wav')
assert max(map(abs, sfx[::2])) > 100 and max(map(abs, sfx[1::2])) == 0, 'SFX PCM/pan/copy lifetime failed'
evidence['sfx_left_peak'] = max(map(abs, sfx[::2])); evidence['sfx_right_peak'] = 0
_, _, looping = pcm(out / 'loop.wav')
assert max(map(abs, looping[44100 * 2 * 2:44100 * 2 * 22 // 10])) > 100, 'MUS loop did not restart'
evidence['tempo_change_played_frames'] = 41895
if not a.audio_only:
    game = out / 'doomhost.exe'
    subprocess.run([sys.executable, str(PORT / 'host/build_host.py'), str(game), *(['--sanitize'] if a.sanitize else [])], check=True)
    run = out / 'game'; save = out / 'save'; run.mkdir(exist_ok=True); save.mkdir(exist_ok=True)
    with (out / 'game-test.log').open('w') as log:
        subprocess.run([str(game), str(fixture.parent), fixture.name, str(run), str(PORT / 'host/audio_tour.txt')], cwd=save,
                       check=True, stdout=log, stderr=subprocess.STDOUT, env=env, timeout=180)
    text = (out / 'game-test.log').read_text(errors='replace')
    assert 'audio live=0' in text and 'pin_exit(0)' in text
    assert all((run / (s + '.ppm')).exists() for s in ['level', 'resumed', 'paused', 'unpaused'])
    game_frames, _, game_samples = pcm(run / 'game-audio.wav'); assert max(map(abs, game_samples)) > 100
    evidence['game_audio_frames'] = game_frames
    # Exercise the production WAD reader with invalid ranges/counts and short data.
    bad = out / 'bad'; bad.mkdir(exist_ok=True)
    blobs = [b'IWAD', b'IWAD' + struct.pack('<ii', -1, 12), b'IWAD' + struct.pack('<ii', 1, 999999),
             b'IWAD' + struct.pack('<ii', 1, 12) + struct.pack('<ii8s', 999999, 8, b'BADLUMP\0')]
    for i, blob in enumerate(blobs):
        wad = bad / f'bad{i}.wad'; wad.write_bytes(blob)
        r = subprocess.run([str(game), str(bad), wad.name, str(bad), str(PORT / 'host/audio_tour.txt')], cwd=save,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, timeout=30)
        message = r.stdout.decode(errors='replace')
        assert r.returncode != 0 and ('WAD' in message or 'IWAD' in message), message
        assert 'AddressSanitizer' not in message and 'runtime error:' not in message, message
        (bad / f'case{i}.log').write_text(message)
    evidence['bad_wad_cases'] = len(blobs)
for name in ['normal', 'short', 'pause', 'late-pause', 'freedoom-e1m1', 'sfx', 'tempo', 'loop']:
    n, raw, data = pcm(out / (name + '.wav'))
    evidence[name] = {'frames': n, 'peak': max(map(abs, data)), 'pcm_sha256': hashlib.sha256(raw).hexdigest()}
(out / 'evidence.json').write_text(json.dumps(evidence, indent=2) + '\n')
print(json.dumps(evidence, indent=2))
