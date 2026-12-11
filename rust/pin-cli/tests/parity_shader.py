#!/usr/bin/env python3
"""pin shader parity (docs/shader-savers.md): help, argument errors, shader.json validation,
the engine bundle, the package, `pin shader new`, and the package rules for engine-run
screensavers and licence terms. Fixtures live in a temp folder. Needs glslangValidator and
spirv-val for the compiling cases. MIT."""
import argparse, copy, io, json, os, re, shutil, subprocess, sys, tarfile, tempfile
from pathlib import Path
import zstandard

ROOT = Path(__file__).resolve().parents[3]
IMAGE = 'void mainImage(out vec4 o, in vec2 p) { o = vec4(texture(iChannel0, p / iResolution.xy).rgb + pow(p.x, 2.0) * 0.0, 1.0); }\n'
BUF = '#define M(x) 1.0 x\nvoid mainImage(out vec4 o, in vec2 p) { float a, b = 0.5; if (p.x < 1.0) discard; o = vec4(a + b + M()) + texture(iChannel0, p / iResolution.xy); }\n'
COMMON = 'float two() { return 2.0; }\n'
CUBE = 'void mainCubemap(out vec4 o, in vec2 p, in vec3 ro, in vec3 rd) { o = vec4(rd * two(), 1.0); }\n'
VOL = 'void mainVolume(out vec4 o, in vec3 p) { o = vec4(p / vec3(textureSize(iChannel0, 0)), 1.0); }\n'
BASE = {
    'format': 1, 'id': 'org.example.shader.parity', 'title': 'Parity é', 'version': 3, 'description': 'A test.\n',
    'source': {'author': 'Test Author', 'url': 'https://www.shadertoy.com/view/XXXXXX', 'retrieved': '2026-12-09'},
    'license': {'spdx': 'CC-BY-NC-SA-3.0', 'class': 'A', 'status': 'confirmed', 'page_label': 'x', 'source_header': 'y',
                'attribution': '"Parity" by Test Author, https://www.shadertoy.com/view/XXXXXX', 'text': 'LICENSE.txt'},
    'render': {'width': 320, 'height': 180, 'upscale': 'nearest'},
    'time': {'wrap_s': 600, 'max_delta_s': 0.05, 'scale': 1.5},
    'mouse': {'mode': 'orbit', 'x': 0.4, 'y': 0.6, 'rx': 0.1, 'ry': 0.2, 'period_s': 30, 'button': True},
    'watchdog': {'frozen_s': 10, 'activity': 0.01, 'reseed_s': 100, 'nan': True, 'slow_ms': 40, 'min_height': 91, 'seed_frames': 2},
    'tags': ['shader', 'test'],
    'passes': [
        {'name': 'Image', 'type': 'image', 'file': 'src/image.glsl', 'inputs': [{'channel': 0, 'pass': 'Buffer B', 'filter': 'mipmap', 'wrap': 'repeat'}]},
        {'name': 'Common', 'type': 'common', 'file': 'src/common.glsl'},
        {'name': 'Buffer B', 'type': 'buffer', 'slot': 'B', 'file': 'src/buf.glsl', 'format': 'rgba16f',
         'inputs': [{'channel': 0, 'asset': 'noise-rgba-256', 'filter': 'linear', 'wrap': 'repeat', 'vflip': False}]},
        {'name': 'Buffer A', 'type': 'buffer', 'slot': 'A', 'file': 'src/buf.glsl', 'format': 'rgba32f',
         'inputs': [{'channel': 0, 'pass': 'Buffer A', 'filter': 'nearest'}]},
        {'name': 'Cube A', 'type': 'cubemap', 'size': 64, 'file': 'src/cube.glsl', 'inputs': []},
        {'name': 'Volume A', 'type': 'volume', 'size': [8, 16, 4], 'file': 'src/vol.glsl',
         'inputs': [{'channel': 0, 'pass': 'Volume A', 'filter': 'linear', 'wrap': 'repeat'}]},
    ],
}
BAD = [   # (edits to BASE, release)
    ({'format': 2, 'id': 'Bad', 'title': 'x' * 64, 'version': True, 'description': ''}, False),
    ({'source': {}, 'license': {}}, False),
    ({'license': {'spdx': 'GPL-3.0', 'class': 'Q', 'status': 'maybe', 'page_label': 1, 'attribution': 'nobody', 'text': 'none.txt', 'price': 'any'}}, False),
    ({'source': {'url': 'http://x', 'retrieved': '9 Dec'}}, False),
    ({'license': {'status': 'needs-author-confirmation', 'class': 'C', 'notes': 'ask'}}, True),
    ({'license': {'status': 'incomplete'}, 'source': {'url': ''}}, False),
    ({'render': {'width': 321, 'height': 180, 'upscale': 'cubic', 'glsl': '100'}, 'time': {'wrap_s': -1, 'max_delta_s': 5, 'scale': 'x'},
      'mouse': {'mode': 'drag'}, 'watchdog': {'frozen_s': -1, 'seed_frames': 'two'}, 'compat': [{'file': 'a'}], 'availability': 'maybe'}, False),
    ({'render': {'width': 32, 'height': 18}}, False),
    ({'passes': []}, False),
    ({'passes': [{'name': 'Image', 'type': 'image', 'file': 'src/image.glsl'}, {'name': 'Image', 'type': 'image', 'file': 'src/image.glsl'},
                 {'name': 'T', 'type': 'sound', 'file': 'x'}, {'type': 'image'}, {'name': 'B1', 'type': 'buffer', 'file': 'src/nope.glsl', 'format': 'rgb8'},
                 {'name': 'C1', 'type': 'cubemap', 'size': 100, 'file': 'src/cube.glsl'}, {'name': 'C2', 'type': 'cubemap', 'file': 'src/cube.glsl'},
                 {'name': 'V1', 'type': 'volume', 'size': [1, 2], 'file': 'src/vol.glsl'}, {'name': 'Co', 'type': 'common', 'file': 'src/common.glsl', 'inputs': [1]}]}, False),
    ({'passes': [{'name': 'A1', 'type': 'buffer', 'slot': 'A', 'file': 'src/buf.glsl', 'format': 'rgba32f'},
                 {'name': 'A2', 'type': 'buffer', 'slot': 'A', 'file': 'src/buf.glsl'},
                 {'name': 'Image', 'type': 'image', 'file': 'src/image.glsl', 'inputs': [
                     {'channel': 4, 'pass': 'A1'}, {'channel': 0, 'pass': 'A1', 'filter': 'cubic', 'wrap': 'mirror'}, {'channel': 0, 'asset': 'black'},
                     {'channel': 1, 'pass': 'A1', 'asset': 'black'}, {'channel': 2, 'pass': 'Image'}, {'channel': 3, 'asset': 'nope', 'srgb': True}]}]}, False),
    ({'availability': 'engine-test'}, False),
]


def write(d, sh):
    (d / 'src').mkdir(parents=True, exist_ok=True)
    for name, code in (('image', IMAGE), ('buf', BUF), ('common', COMMON), ('cube', CUBE), ('vol', VOL)):
        (d / 'src' / f'{name}.glsl').write_text(code, newline='\n')
    (d / 'LICENSE.txt').write_text('Licence notice for the parity fixture, long enough.\n', newline='\n')
    (d / 'ATTRIBUTION.md').write_text('# Parity\n', newline='\n')
    (d / 'shader.json').write_text(json.dumps(sh, ensure_ascii=False), encoding='utf-8')


def merged(over):
    sh = copy.deepcopy(BASE)
    for k, v in over.items():
        sh[k] = {**sh[k], **v} if isinstance(v, dict) and v and isinstance(sh.get(k), dict) else v
    return sh


def main():
    ap = argparse.ArgumentParser(__doc__)
    ap.add_argument('--binary', type=Path, default=ROOT / 'rust/pin-cli/target/debug/pin.exe')
    a = ap.parse_args()
    tools = {'py': [sys.executable, str(ROOT / 'tools/pin.py')], 'rs': [str(a.binary.resolve())]}
    env = dict(os.environ, PINSTANT_SDK=str(ROOT), PIN_REQUIRE_NATIVE='1', COLUMNS='80', NO_COLOR='1', PYTHON_COLORS='0')
    env.pop('PIN_PY', None)

    def run(which, args, cwd=None):
        r = subprocess.run(tools[which] + args, env=env, cwd=cwd, capture_output=True, timeout=300)
        return r.returncode, r.stdout.replace(b'\r\n', b'\n'), r.stderr.replace(b'\r\n', b'\n')

    def same(args, cwd=None, mapper=None):
        p, r = run('py', args, cwd), run('rs', args, cwd)
        if mapper:
            p, r = mapper(p, 'py'), mapper(r, 'rs')
        assert p == r, f'{args}\n python: {p}\n native: {r}'
        return p

    n = 0
    for args in ([], ['--help'], ['new', '--help'], ['check', '--help'], ['package', '--help'], ['bundle', '--help'], ['frob'],
                 ['new'], ['bundle'], ['bundle', 'x'], ['new', 'x'], ['check', '--bogus'], ['--bogus']):
        same(['shader'] + args); n += 1
    print(f'{n} help and argument-error routes match')
    with tempfile.TemporaryDirectory(prefix='shader-parity-') as directory:
        tmp = Path(directory)
        n = 0
        for over, release in BAD:
            for which in ('py', 'rs'):
                write(tmp / which / 'bad', merged(over))
            # placeholder art (pin art) compresses differently: the art parity test compares its pixels
            sizes = lambda b: re.sub(rb'\(14 files, \d+ bytes -> \d+ bytes\)', b'(14 files)', b)
            swap = lambda out, which: (out[0], sizes(out[1].replace(str(tmp / which).encode(), b'TMP')), out[2].replace(str(tmp / which).encode(), b'TMP'))
            rc = None
            for cmd in (['check'], ['package']):
                p = run('py', ['shader'] + cmd + [str(tmp / 'py' / 'bad')] + (['--release'] if release else []))
                r = run('rs', ['shader'] + cmd + [str(tmp / 'rs' / 'bad')] + (['--release'] if release else []))
                assert swap(p, 'py') == swap(r, 'rs'), f'{over}\n python: {p}\n native: {r}'
                rc = p[0]
            n += 1
            assert rc == 1 or over.get('license', {}).get('status') == 'incomplete', (over, rc)
            for which in ('py', 'rs'):
                shutil.rmtree(tmp / which / 'bad')
        print(f'{n} shader.json validation cases match (errors, warnings, exit codes)')

        for which in ('py', 'rs'):
            write(tmp / which / 'good', BASE)
        outs = {}
        for which in ('py', 'rs'):
            d = tmp / which / 'good'
            c = run(which, ['shader', 'check', str(d)])
            b = run(which, ['shader', 'bundle', str(d), '-o', str(tmp / which / 'out' / 'shader.pshd')])
            k = run(which, ['shader', 'package', str(d)])
            assert c[0] == 0 and b[0] == 0 and k[0] == 0, (which, c, b, k)
            raw = zstandard.ZstdDecompressor().decompress((d / 'dist' / 'org.example.shader.parity-3.tar.zst').read_bytes(), max_output_size=1 << 28)
            members = {}
            with tarfile.open(fileobj=io.BytesIO(raw)) as tf:
                for m in tf.getmembers():
                    members[m.name] = tf.extractfile(m).read() if m.isfile() else None
            man = json.loads(members.pop('manifest.json'))
            for key in ('sdk_built',):
                man.pop(key, None)
            files = {f['path']: (f['size'], f['sha256']) for f in man.pop('files')}
            pngs = {k for k in members if k.endswith('.png')}      # pin art: compared by the art parity test
            outs[which] = dict(check=(c[1], c[2]), bundle=(tmp / which / 'out' / 'shader.pshd').read_bytes(),
                               package_out=(re.sub(rb'files, \d+ bytes -> \d+ bytes', b'files', k[1].replace(str(tmp / which).encode(), b'TMP')), k[2]), manifest=man,
                               members={k: v for k, v in members.items() if k not in pngs}, names=sorted(members),
                               files={k: v for k, v in files.items() if k not in pngs},
                               report=(d / 'build' / 'report.json').read_bytes(), pin_json=(d / 'build' / 'project' / 'pin.json').read_bytes())
        for key in outs['py']:
            assert outs['py'][key] == outs['rs'][key], f'{key} differs\n python: {str(outs["py"][key])[:3000]}\n native: {str(outs["rs"][key])[:3000]}'
        m = outs['py']['manifest']
        assert m['type'] == 'app' and m['requires']['format'] == 'shadertoy' and m['license_terms']['price'] == 'free-only'
        print(f'check output, bundle ({len(outs["py"]["bundle"])} bytes), package ({len(outs["py"]["names"])} members), manifest, report and pin.json match')

        src = tmp / 'unpacked'
        src.mkdir()
        (src / 'image.glsl').write_text(IMAGE, newline='\n')
        (src / 'buffer-a.glsl').write_text(BUF, newline='\n')
        (src / 'buf-x.glsl').write_text(BUF, newline='\n')
        (src / 'common.glsl').write_text(COMMON, newline='\n')
        (src / 'ATTRIBUTION.md').write_text('# x\n', newline='\n')
        (src / 'shadertoy-AbCdEf.json').write_text('[]', newline='\n')
        (src / 'passes.json').write_text(json.dumps({
            'source': 'https://www.shadertoy.com/view/AbCdEf',
            'info': {'id': 'AbCdEf', 'name': 'Näme', 'username': 'someone', 'description': 'd', 'parentid': '', 'ai_disclosure': 2},
            'passes': [
                {'name': 'Image', 'type': 'image', 'file': 'image.glsl', 'outputs': [], 'inputs': [
                    {'channel': 1, 'id': 'k', 'type': 'keyboard', 'filter': 'nearest', 'wrap': 'clamp', 'vflip': 'true'},
                    {'channel': 0, 'id': 'o1', 'type': 'buffer', 'filter': 'linear', 'wrap': 'clamp', 'vflip': True},
                    {'channel': 2, 'id': 't', 'type': 'texture', 'filepath': '/media/a/f735bee5b64ef98879dc618b016ecf7939a5756040c2cde21ccb15e69a6e1cfb.png', 'filter': 'mipmap', 'wrap': 'repeat', 'vflip': False},
                    {'channel': 3, 'id': 'u', 'type': 'texture', 'filepath': '/media/a/unknown.jpg', 'filter': 'linear', 'wrap': 'repeat', 'vflip': 'false'}]},
                {'name': 'Buffer A', 'type': 'buffer', 'file': 'buffer-a.glsl', 'outputs': [{'id': 'o1', 'channel': 0}],
                 'inputs': [{'channel': 0, 'id': 'zz', 'sourcePass': 'Buffer A', 'type': 'buffer', 'filter': 'nearest', 'wrap': 'clamp', 'vflip': True}]},
                {'name': 'Buf X', 'type': 'buffer', 'file': 'buf-x.glsl', 'outputs': [{'id': 'o2', 'channel': 0}], 'inputs': []},
                {'name': 'Common', 'type': 'common', 'file': 'common.glsl', 'outputs': [], 'inputs': []}]}, ensure_ascii=False), encoding='utf-8')
        res = {}
        for which in ('py', 'rs'):
            for label, extra in (('a', ['--id', 'org.example.shader.made', '--retrieved', '2026-12-09']), ('b', [])):
                d = tmp / which / f'new-{label}'
                r = run(which, ['shader', 'new', str(d), '--from-shadertoy', str(src)] + extra)
                assert r[0] == 0, (which, r)
                res[which, label] = (r[1].replace(str(tmp / which).encode(), b'TMP'), r[2], (d / 'shader.json').read_bytes(),
                                     sorted(str(p.relative_to(d)).replace('\\', '/') for p in d.rglob('*')))
        for label in ('a', 'b'):
            assert res['py', label] == res['rs', label], f'new {label}\n python: {res["py", label]}\n native: {res["rs", label]}'
        print('pin shader new: output, shader.json and copied files match')

        # package rules: engine-run screensaver apps and licence terms (pin pkg validate)
        staged = tmp / 'staged'
        shutil.copytree(tmp / 'py' / 'good' / 'build' / 'project' / 'build' / 'pkg', staged)
        base = json.loads((staged / 'manifest.json').read_text(encoding='utf-8'))
        edits = [{}, {'category': 'Tools'}, {'category': 5}, {'license_terms': None}, {'license_terms': None, 'price': 5}, {'license_terms': None, 'price': 0}, {'license_terms': 'x'}, {'license': 'MIT', 'license_terms': None},
                 {'license_terms': {**base['license_terms'], 'price': 'any'}}, {'license_terms': {**base['license_terms'], 'non_commercial': False}},
                 {'license_terms': {**base['license_terms'], 'share_alike': 'yes', 'author': ''}}, {'license_terms': {'price': 'gold'}},
                 {'price': 5}, {'price': 0}, {'price': None}, {'license': 'MIT', 'license_terms': {**base['license_terms'], 'price': 'any'}, 'price': 5},
                 {'entry': 'game.elf'}, {'abi': {'major': 1, 'minor': 0}}, {'sdk_api': 1}, {'requires': None}, {'content': []}]
        n = 0
        for e in edits:
            m = copy.deepcopy(base)
            for k, v in e.items():
                if v is None and k != 'price':
                    m.pop(k, None)
                else:
                    m[k] = v
            (staged / 'manifest.json').write_text(json.dumps(m, indent=2, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
            obs = []
            for cmd in ([sys.executable, str(ROOT / 'tools/pinpkg/pinpkg.py')], tools['rs'] + ['pkg']):
                r = subprocess.run(cmd + [str(staged), '--check'], env=env, capture_output=True, timeout=30)
                obs.append((r.returncode, r.stdout.replace(b'\r\n', b'\n'), r.stderr.replace(b'\r\n', b'\n')))
            assert obs[0] == obs[1], f'{e}\n python: {obs[0]}\n native: {obs[1]}'
            n += 1
        print(f'{n} engine-run screensaver and licence-terms package cases match')


if __name__ == '__main__':
    main()
