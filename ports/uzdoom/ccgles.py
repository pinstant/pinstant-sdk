import json,subprocess,sys,shlex,os
e=next(x for x in json.load(open('arm/compile_commands.json')) if x['file'].endswith('/d_main.cpp'))
cmd=shlex.split(e['command'])
for name in sys.argv[1:]:
 subprocess.run(cmd[:cmd.index('-o')]+['-I'+os.getcwd()+'/src/src/common/rendering/gles','-I'+os.getcwd()+'/inc','-O1','-c',os.path.abspath(name),'-o',os.path.abspath(name+'.o')],cwd='arm',check=True)
