# SPDX-License-Identifier: MIT
"""Tests for pin shader (tools/pinshader) and the package rules it relies on (tools/pinpkg).

    python -m pytest tests/tools/test_pinshader.py

The tests that compile need glslangValidator and spirv-val (LunarG Vulkan SDK or the
distribution's glslang-tools + spirv-tools); they are skipped without them.
"""
import importlib.util
import json
import os
import shutil
import struct
import subprocess
import sys

import pytest

SDK = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
PIN = os.path.join(SDK, 'tools', 'pin.py')


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ps = load('pinshader', os.path.join(SDK, 'tools', 'pinshader', 'pinshader.py'))
pinpkg = load('pinpkg', os.path.join(SDK, 'tools', 'pinpkg', 'pinpkg.py'))


def have_tools():
    try:
        ps.find_tool('glslangValidator'), ps.find_tool('spirv-val')
        return True
    except ps.ShaderError:
        return False


needs_tools = pytest.mark.skipif(not have_tools(), reason='glslangValidator / spirv-val not installed')

IMAGE = 'void mainImage(out vec4 o, in vec2 p) { o = vec4(p / iResolution.xy, 0.5 + 0.5 * sin(iTime), 1.0); }\n'


def make(tmp_path, **over):
    d = tmp_path / 'shader'
    (d / 'src').mkdir(parents=True, exist_ok=True)
    (d / 'src' / 'image.glsl').write_text(IMAGE)
    (d / 'LICENSE.txt').write_text('MIT License\n\nCopyright (c) 2026 Test Author\n\nPermission is hereby granted ...\n')
    sh = {
        'format': 1, 'id': 'org.example.shader.test', 'title': 'Test', 'version': 1, 'description': 'A test.',
        'source': {'author': 'Test Author', 'url': 'https://www.shadertoy.com/view/XXXXXX', 'retrieved': '2026-12-09'},
        'license': {'spdx': 'MIT', 'class': 'A', 'status': 'confirmed', 'page_label': 'MIT', 'source_header': 'The MIT License',
                    'attribution': '"Test" by Test Author, https://www.shadertoy.com/view/XXXXXX', 'text': 'LICENSE.txt'},
        'render': {'width': 320, 'height': 180, 'upscale': 'linear'},
        'passes': [{'name': 'Image', 'type': 'image', 'file': 'src/image.glsl', 'inputs': []}],
    }
    for k, v in over.items():
        if isinstance(v, dict) and isinstance(sh.get(k), dict):
            sh[k] = {**sh[k], **v}
        else:
            sh[k] = v
    (d / 'shader.json').write_text(json.dumps(sh))
    return str(d), sh


def errors(tmp_path, release=False, **over):
    d, sh = make(tmp_path, **over)
    return ps.validate(sh, d, release)[0]


# ------------------------------------------------------------------ licence rules
def test_valid_shader_has_no_errors(tmp_path):
    assert errors(tmp_path) == []


def test_licence_block_is_mandatory(tmp_path):
    d, sh = make(tmp_path)
    del sh['license']
    assert any('missing "license"' in e for e in ps.validate(sh, d)[0])


@pytest.mark.parametrize('spdx', ['GPL-3.0-only', 'CC-BY-NC-ND-4.0', 'Proprietary', ''])
def test_unaccepted_licences_are_refused(tmp_path, spdx):
    assert errors(tmp_path, license={'spdx': spdx})


@pytest.mark.parametrize('spdx', list(ps.LICENCES))
def test_accepted_licences(tmp_path, spdx):
    assert errors(tmp_path, license={'spdx': spdx}) == []


def test_attribution_must_name_the_author(tmp_path):
    assert any('name the author' in e for e in errors(tmp_path, license={'attribution': '"Test", from Shadertoy'}))


def test_source_url_and_date_are_needed(tmp_path):
    assert errors(tmp_path, source={'url': ''})
    assert errors(tmp_path, source={'retrieved': 'last week'})
    assert errors(tmp_path, source={'url': 'http://insecure.example/x'})


def test_incomplete_source_builds_but_never_releases(tmp_path):
    over = dict(source={'url': '', 'retrieved': ''}, license={'status': 'incomplete'})
    assert errors(tmp_path, **over) == []
    assert any('--release' in e for e in errors(tmp_path, release=True, **over))


def test_release_needs_a_confirmed_licence(tmp_path):
    assert errors(tmp_path, release=True) == []
    assert errors(tmp_path, release=True, license={'status': 'needs-author-confirmation'})
    # a page label alone (class C) or a contradicted one (X) needs the author's word on record
    assert errors(tmp_path, release=True, license={'class': 'C'})
    assert errors(tmp_path, release=True, license={'class': 'C', 'author_confirmation': 'email from the author, 2026-12-10'}) == []


def test_own_work_needs_no_url(tmp_path):
    assert errors(tmp_path, source={'author': 'Test Author', 'url': None, 'retrieved': None}, license={'class': 'own'}) == []


def test_non_commercial_manifest_is_free_only(tmp_path):
    d, sh = make(tmp_path, license={'spdx': 'CC-BY-NC-SA-4.0'})
    m = ps.manifest_for(sh)
    lt = m['license_terms']
    assert lt['non_commercial'] is True and lt['share_alike'] is True and lt['price'] == 'free-only'
    assert 'non-commercial' in m['description'] and 'share-alike' in m['description'] and 'Test Author' in m['description']
    assert m['type'] == 'app' and m['category'] == 'Screen savers' and m['requires'] == {'format': 'shadertoy', 'format_api': 1}
    assert 'preview' not in m, 'a shader package is an ordinary package: the licence gates decide'
    assert pinpkg.validate_license_terms(m) == []
    # the lock cannot be lifted by editing the manifest
    for bad in ({'price': 'any'}, {'non_commercial': False}, {'share_alike': False}):
        assert pinpkg.validate_license_terms({**m, 'license_terms': {**lt, **bad}})
    assert pinpkg.validate_license_terms({**m, 'price': 199})
    # packages older than this rule carry no license_terms: still valid, but never priced
    assert pinpkg.validate_license_terms({'license': 'CC-BY-NC-SA-4.0'}) == []
    assert pinpkg.validate_license_terms({'license': 'CC-BY-NC-SA-4.0', 'price': 0}) == []
    assert pinpkg.validate_license_terms({'license': 'CC-BY-NC-SA-4.0', 'price': 199})


def test_permissive_manifest_may_be_priced(tmp_path):
    d, sh = make(tmp_path)
    m = ps.manifest_for(sh)
    assert m['license_terms']['price'] == 'any' and m['license_terms']['non_commercial'] is False
    assert pinpkg.validate_license_terms({**m, 'price': 199}) == []


def test_cc0_needs_no_attribution_flag(tmp_path):
    d, sh = make(tmp_path, license={'spdx': 'CC0-1.0'})
    assert ps.manifest_for(sh)['license_terms']['attribution_required'] is False


# ------------------------------------------------------------------ pass graph rules
def test_graph_rules(tmp_path):
    d, sh = make(tmp_path)
    (tmp_path / 'shader' / 'src' / 'a.glsl').write_text(IMAGE)
    buf = {'name': 'Buffer A', 'type': 'buffer', 'slot': 'A', 'file': 'src/a.glsl', 'inputs': []}
    img = sh['passes'][0]
    ok = lambda passes: ps.validate({**sh, 'passes': passes}, d)[0]
    assert ok([buf, img]) == []
    assert ok([buf]), 'an image pass is needed'
    assert ok([buf, {**buf, 'name': 'Buffer B'}, img]), 'two buffers in one slot'
    assert ok([{**buf, 'slot': 'E'}, img])
    assert ok([buf, {**img, 'inputs': [{'channel': 0, 'pass': 'Nowhere'}]}])
    assert ok([buf, {**img, 'inputs': [{'channel': 0, 'asset': 'not-an-asset'}]}])
    assert ok([buf, {**img, 'inputs': [{'channel': 4, 'pass': 'Buffer A'}]}])
    assert ok([buf, {**img, 'inputs': [{'channel': 0, 'pass': 'Buffer A'}, {'channel': 0, 'asset': 'keyboard'}]}])
    assert ok([buf, {**img, 'inputs': [{'channel': 0, 'pass': 'Buffer A', 'asset': 'keyboard'}]}])
    # V3D 4.2 cannot filter RGBA32F: such a target may only be read with nearest
    f32 = {**buf, 'format': 'rgba32f'}
    assert ok([f32, {**img, 'inputs': [{'channel': 0, 'pass': 'Buffer A', 'filter': 'linear'}]}])
    assert ok([f32, {**img, 'inputs': [{'channel': 0, 'pass': 'Buffer A', 'filter': 'nearest'}]}]) == []
    cube = {'name': 'Cube A', 'type': 'cubemap', 'file': 'src/a.glsl', 'size': 256, 'inputs': []}
    vol = {'name': 'Volume A', 'type': 'volume', 'file': 'src/a.glsl', 'size': [32, 32, 32], 'inputs': []}
    assert ok([cube, vol, img]) == []
    assert ok([{**cube, 'size': 100}, img]) and ok([{**vol, 'size': [32, 32]}, img]) and ok([cube, {**cube, 'name': 'Cube B'}, img])


def test_pass_order_is_shadertoys():
    names = lambda ps_: [p['name'] for p in ps.pass_order(ps_)]
    passes = [{'name': 'Image', 'type': 'image'}, {'name': 'V', 'type': 'volume'}, {'name': 'B', 'type': 'buffer', 'slot': 'B'},
              {'name': 'Common', 'type': 'common'}, {'name': 'C', 'type': 'cubemap'}, {'name': 'A', 'type': 'buffer', 'slot': 'A'}]
    assert names(passes) == ['A', 'B', 'C', 'V', 'Image']


# ------------------------------------------------------------------ compiling
@needs_tools
def test_check_and_bundle(tmp_path):
    d, sh = make(tmp_path)
    r = subprocess.run([sys.executable, PIN, 'shader', 'check', d], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    assert 'OK' in r.stdout and 'MIT' in r.stdout
    out = tmp_path / 'x.pshd'
    r = subprocess.run([sys.executable, PIN, 'shader', 'bundle', d, '-o', str(out)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    b = out.read_bytes()
    magic, version, total, n = struct.unpack_from('<4I', b)
    assert (magic, version, total, n) == (ps.PSHD_MAGIC, 1, len(b), 1)
    assert struct.unpack_from('<2H', b, 16) == (320, 180)
    off, size = struct.unpack_from('<II', b, 220 + 36)
    assert struct.unpack_from('<I', b, off)[0] == 0x07230203 and off + size == len(b)      # a SPIR-V module


@needs_tools
def test_compile_error_names_the_source_file(tmp_path):
    d, sh = make(tmp_path)
    (tmp_path / 'shader' / 'src' / 'image.glsl').write_text('void mainImage(out vec4 o, in vec2 p) { o = nothing; }\n')
    r = subprocess.run([sys.executable, PIN, 'shader', 'check', d], capture_output=True, text=True)
    assert r.returncode == 1 and 'src/image.glsl' in r.stderr and 'nothing' in r.stderr


@needs_tools
def test_web_habits_compile(tmp_path):
    """Source that WebGL takes and a strict compiler does not: an empty macro argument, a read
    of a local that was never written, pow() of a negative base with a whole exponent."""
    d, sh = make(tmp_path)
    (tmp_path / 'shader' / 'src' / 'image.glsl').write_text(
        '#define S(d) (p + (d + 0.))\n'
        'void mainImage(out vec4 o, in vec2 p) { vec2 a, b = vec2(0); a += S(); o = vec4(a, pow(p.x - 9e9, 2.0), b.x); }\n')
    sh, pshd, report = ps.check(d, quiet=True)
    assert report[0]['instructions'] > 5


def test_zero_init_locals_rewrites_function_variables():
    # header, OpTypeFloat %1 32, OpTypePointer %2 Function %1, OpTypeVoid %3, OpTypeFunction %4 %3,
    # OpFunction %3 %5 None %4, OpLabel %6, OpVariable %2 %7 Function, OpReturn, OpFunctionEnd
    w = [0x07230203, 0x00010000, 0, 8, 0,
         (3 << 16) | 22, 1, 32, (4 << 16) | 32, 2, 7, 1, (2 << 16) | 19, 3, (3 << 16) | 33, 4, 3,
         (5 << 16) | 54, 3, 5, 0, 4, (2 << 16) | 248, 6, (4 << 16) | 59, 2, 7, 7, (1 << 16) | 253, (1 << 16) | 56]
    out, n = ps.zero_init_locals(struct.pack('<%dI' % len(w), *w))
    o = struct.unpack('<%dI' % (len(out) // 4), out)
    assert n == 1 and o[3] == 9                       # one variable fixed, one new id
    assert ((3 << 16) | 46, 1, 8) == o[17:20]         # OpConstantNull %float %8, before the function
    assert ((5 << 16) | 59, 2, 7, 7, 8) == o[27:32]   # OpVariable ... Function %8


def test_new_from_unpacked_definition(tmp_path):
    src = tmp_path / 'unpacked'
    src.mkdir()
    (src / 'image.glsl').write_text(IMAGE)
    (src / 'buffer-a.glsl').write_text(IMAGE)
    (src / 'passes.json').write_text(json.dumps({
        'source': 'https://www.shadertoy.com/view/XXXXXX',
        'info': {'id': 'XXXXXX', 'name': 'From The Site', 'username': 'someone', 'description': 'd'},
        'passes': [
            {'name': 'Image', 'type': 'image', 'file': 'image.glsl', 'outputs': [],
             'inputs': [{'channel': 0, 'id': 'bufA', 'type': 'buffer', 'filter': 'linear', 'wrap': 'clamp', 'vflip': 'true'},
                        {'channel': 1, 'id': 'kb', 'type': 'keyboard', 'filter': 'nearest', 'wrap': 'clamp', 'vflip': 'true'},
                        {'channel': 2, 'id': 'tex', 'type': 'texture', 'filepath': '/media/a/f735bee5b64ef98879dc618b016ecf7939a5756040c2cde21ccb15e69a6e1cfb.png',
                         'filter': 'mipmap', 'wrap': 'repeat', 'vflip': 'true'}]},
            {'name': 'Buffer A', 'type': 'buffer', 'file': 'buffer-a.glsl', 'outputs': [{'id': 'bufA', 'channel': 0}], 'inputs': []}]}))
    d = tmp_path / 'pkg'
    r = subprocess.run([sys.executable, PIN, 'shader', 'new', str(d), '--from-shadertoy', str(src), '--retrieved', '2026-12-09'],
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    sh = json.loads((d / 'shader.json').read_text())
    ins = {i['channel']: i for i in sh['passes'][1]['inputs']} if sh['passes'][1]['name'] == 'Image' else {i['channel']: i for i in sh['passes'][0]['inputs']}
    assert ins[0]['pass'] == 'Buffer A' and ins[1]['asset'] == 'keyboard' and ins[2]['asset'] == 'noise-rgba-256'
    assert sh['license']['status'] == 'incomplete' and sh['source']['author'] == 'someone'
    # the licence block starts as TODO: nothing can be checked, built or released until a person fills it in
    assert ps.validate(sh, str(d))[0]


# ------------------------------------------------------------------ pinpkg: engine-run screensavers
def base_manifest(**over):
    m = {'id': 'org.example.shader.x', 'title': 'X', 'version': 1, 'version_name': '1.0', 'creator': {'id': 'c', 'name': 'C'},
         'type': 'app', 'category': 'Screen savers', 'requires': {'format': 'shadertoy', 'format_api': 1},
         'content': ['shader/shader.pshd'], 'description': 'x', 'license': 'MIT', 'suspend': 'none',
         'age_rating': {'system': 'PEGI', 'value': 3}, 'sdk_min': '1.0.0-rc16', 'sdk_version': '1.0.0-rc16', 'sdk_built': '1.0.0-rc16',
         'media': {'icon': 'media/icon.png', 'hero': 'media/hero.png', 'logo': 'media/logo.png', 'card': 'media/card.png', 'cover': 'media/cover.png'}}
    m.update(over)
    return m


def test_pinpkg_only_screensaver_apps_may_be_engine_run():
    v = pinpkg.validate_manifest if hasattr(pinpkg, 'validate_manifest') else None
    if v is None:
        pytest.skip('pinpkg has no validate_manifest')
    good = v(base_manifest())
    bad = v(base_manifest(category='Tools'))
    assert any('only a screensaver app' in e for e in bad) and not any('only a screensaver app' in e for e in good)


def test_seed_frames_and_availability(tmp_path):
    d, sh = make(tmp_path, watchdog={'seed_frames': 2})
    assert ps.validate(sh, d)[0] == []
    assert errors(tmp_path, watchdog={'seed_frames': -1})
    assert errors(tmp_path, availability='sometimes')
    assert errors(tmp_path, availability='engine-test') == []


@needs_tools
def test_engine_test_shaders_are_never_packaged(tmp_path):
    d, _ = make(tmp_path, availability='engine-test', watchdog={'seed_frames': 3})
    out = os.path.join(d, 'x.pshd')
    assert subprocess.run([sys.executable, PIN, 'shader', 'bundle', d, '-o', out]).returncode == 0
    assert struct.unpack_from('<I', open(out, 'rb').read(), 76)[0] == 3       # pshd_header.seed_frames
    r = subprocess.run([sys.executable, PIN, 'shader', 'package', d], capture_output=True, text=True)
    assert r.returncode == 1 and 'engine-test' in r.stderr and not os.path.isdir(os.path.join(d, 'dist'))


def test_pinpub_refuses_an_unconfirmed_licence(tmp_path):
    sys.path.insert(0, os.path.join(SDK, 'tools', 'pinpub'))
    import pinpub
    from pathlib import Path
    for status, refused in (('confirmed', False), ('needs-author-confirmation', True), ('incomplete', True)):
        pinpub._package_manifest = lambda p, s=status: {'id': 'x', 'license_terms': {'status': s}}
        try:
            pinpub._refuse_preview(Path('x.tar.zst'))
            assert not refused
        except pinpub.Fail as e:
            assert refused and 'not confirmed' in str(e)
