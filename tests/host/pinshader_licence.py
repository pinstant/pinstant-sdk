"""pin shader --release licence rule (publishing policy 2026-12-12). MIT."""
import importlib.util, os, tempfile, json
root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
spec = importlib.util.spec_from_file_location('pinshader', os.path.join(root, 'tools', 'pinshader', 'pinshader.py'))
ps = importlib.util.module_from_spec(spec); spec.loader.exec_module(ps)

def package(d, spdx, cls, basis=None, confirm=None, page=''):
    lic = {'spdx': spdx, 'class': cls, 'status': 'confirmed', 'page_label': page, 'source_header': '',
           'attribution': '"T" by someone', 'text': 'LICENSE.txt'}
    if basis: lic['basis'] = basis
    if confirm: lic['author_confirmation'] = confirm
    return {'format': 1, 'id': 'org.test.shader.t', 'title': 'T', 'version': 1, 'description': 'd',
            'source': {'author': 'someone', 'url': 'https://www.shadertoy.com/view/x', 'retrieved': '2026-12-12'},
            'license': lic, 'render': {'width': 640, 'height': 360},
            'passes': [{'name': 'Image', 'type': 'image', 'file': 'src/image.glsl', 'inputs': []}]}

def release_errors(sh, d):
    E, _ = ps.validate(sh, d, release=True)
    return [e for e in E if '--release' in e or 'basis' in e]

with tempfile.TemporaryDirectory() as d:
    os.makedirs(os.path.join(d, 'src'))
    open(os.path.join(d, 'src', 'image.glsl'), 'w').write('void mainImage(out vec4 o, in vec2 p) { o = vec4(1); }\n')
    open(os.path.join(d, 'LICENSE.txt'), 'w').write('licence text, long enough to count\n')
    cases = [
        ('stated in the source, MIT', package(d, 'MIT', 'A', 'source'), False),
        ('stated in the source, NC-SA 3.0 against an MIT page label', package(d, 'CC-BY-NC-SA-3.0', 'X', 'source', page='MIT'), False),
        ('nothing in the source, the page default', package(d, 'CC-BY-NC-SA-4.0', 'B', 'page-default', page='CC-BY-NC-SA-4.0'), False),
        ('MIT on the page only', package(d, 'MIT', 'C', 'page-only', page='MIT'), True),
        ('MIT on the page only, confirmed', package(d, 'MIT', 'C', 'page-only', 'author, 2026-12-12, comment', page='MIT'), False),
        ('page-default used for a non-default licence', package(d, 'MIT', 'B', 'page-default', page='MIT'), True),
        ('no basis, class B (old rule)', package(d, 'CC-BY-4.0', 'B'), True),
        ('no basis, class A (old rule)', package(d, 'CC-BY-4.0', 'A'), False),
    ]
    for name, sh, refused in cases:
        errs = release_errors(sh, d)
        assert bool(errs) == refused, (name, errs)
    m = ps.manifest_for(package(d, 'CC-BY-NC-SA-4.0', 'B', 'page-default', page='CC-BY-NC-SA-4.0'))
    assert m['license_terms']['price'] == 'free-only' and m['license_terms']['non_commercial'] and m['license_terms']['basis'] == 'page-default'
print('pinshader licence: OK')
