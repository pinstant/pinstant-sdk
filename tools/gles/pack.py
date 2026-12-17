# SPDX-License-Identifier: MIT
import hashlib, json, pathlib, sys, zstandard, subprocess
sdk=pathlib.Path(sys.argv[1])
dest=sdk/'prebuilt'/'pgl-gles'
(dest/'aarch64').mkdir(parents=True,exist_ok=True)
def sha(buf):return hashlib.sha256(buf).hexdigest()
data=pathlib.Path('driver.a').read_bytes()
packed=zstandard.ZstdCompressor(level=15).compress(data)
file='aarch64/libpgl-gles.a.zst'
prov={
    'version':'0.1.0',
    'target':'Pinstant AArch64, Raspberry Pi 4 / 400, V3D 4.2',
    'mesa':{'repository':'https://gitlab.freedesktop.org/mesa/mesa','commit':'6be233ccd4e4d24ffa8db6530c67729d2027a21c'},
    'library':{'file':file,'bytes':len(data),'sha256':sha(data),'zst_bytes':len(packed),'zst_sha256':sha(packed)},
    'gcc':subprocess.check_output(['aarch64-linux-gnu-gcc','-dumpfullversion'],text=True).strip(),
    'runtime':'Selected private libstdc++ and libgcc objects plus SDK libpinstdcxx. See prebuilt/libstdcxx/provenance.json.',
    'sources':{str(p.relative_to(sdk)):sha(p.read_bytes().replace(b'\r\n',b'\n')) for d in ['runtime/pgl-gles','tools/gles','include/pgl/pgl_gles.h','include/GLES2','include/GLES3','include/KHR'] for p in sorted((sdk/d).glob('*') if (sdk/d).is_dir() else [sdk/d]) if p.is_file() and p.suffix in ('.h','.c','.S','.py','.ini','.sh')}}
(dest/file).write_bytes(packed)
(dest/'provenance.json').write_text(json.dumps(prov,indent=2)+'\n')
print(prov['library'])
