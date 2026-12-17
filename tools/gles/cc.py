# Build with Mesa's generated headers and matching feature macros.
import json, os, shlex, subprocess, sys
db = json.load(open('build/compile_commands.json'))
def template(name):
    command=shlex.split(next(t['command'] for t in db if t['file'].endswith('/'+name)))
    return command[:command.index('-MD')]
base = template('v3d_screen.c')
dirs = [x for x in template('st_manager.c') if x.startswith('-I')]
for f in sys.argv[1:]:
    cmd = [*base,*dirs,'-Isrc/mesa/glapi','-I../sdkinc','-I../port',
           '-Wno-unused-parameter',
           '-Wno-missing-prototypes','-Wno-error','-fdiagnostics-color=never','-O2',
           '-c',os.path.abspath(f),'-o',os.path.abspath('port/'+os.path.basename(f)+'.o')]
    subprocess.run(cmd,cwd='build',check=True)
