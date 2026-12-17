import json, os, shlex, subprocess, concurrent.futures
from pathlib import Path
commands=json.loads(Path('arm/compile_commands.json').read_text())
inc=[f'-I{Path.cwd()}/inc',f'-I{Path.cwd()}/store',f'-I{Path.cwd()}/src/src/common/rendering/gles']
def compile_file(name):
 e=next(x for x in commands if x['file'].endswith('/'+('d_main.cpp' if name=='pingles.cpp' else name)))
 cmd=shlex.split(e['command']); out=Path.cwd()/'store'/(name+'.o')
 if name=='pingles.cpp': f=str(Path.cwd()/'store'/name)
 else:f=e['file']
 if out.exists() and max(Path(f).stat().st_mtime,(Path.cwd()/'store/pinsound.h').stat().st_mtime)<out.stat().st_mtime:return
 with open(str(out)+'.log','wb') as log:
    subprocess.run(cmd[:cmd.index('-o')]+inc+['-O1','-c',f,'-o',str(out)],cwd='arm',check=True,stdout=log,stderr=subprocess.STDOUT)
with concurrent.futures.ThreadPoolExecutor(max_workers=6) as ex:
 list(ex.map(compile_file,['i_sound.cpp','music.cpp','i_music.cpp','files.cpp','gles_framebuffer.cpp','pingles.cpp']))
