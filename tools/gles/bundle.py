from pathlib import Path
import subprocess,re,sys
gcc=Path('/usr/lib/gcc-cross/aarch64-linux-gnu/11')
ar='aarch64-linux-gnu-ar'
nm='aarch64-linux-gnu-nm'
objcopy='aarch64-linux-gnu-objcopy'
archives=[Path('build')/a for a in Path('libs').read_text().splitlines()]
parts=sorted(Path('port').glob('*.o'))
symbols=subprocess.check_output([nm,'-g','--defined-only','port/libgles2_public.c.o','port/context.c.o'],text=True)
exports=re.findall(r' T ((?:gl[A-Z]|pgl_es_)\w+)',symbols)
assert 'glGetString' in exports and 'pgl_es_init' in exports
Path('exports').write_text('\n'.join(exports)+'\n')
roots=['-u'+s for s in exports]
runtime=[Path('lib/libpinstdcxx.a'),gcc/'libstdc++.a',gcc/'libgcc.a',gcc/'libgcc_eh.a']
probe=['ld.lld','-pie','--no-dynamic-linker','--trace','--gc-sections','-nostdlib','-T','pinstant.ld','-e','_pin_start','-o','probe.elf','main.o','note.o',*roots,*parts,*archives,runtime[0],'lib/libpin.a','lib/libc.a','lib/libm.a',*runtime[1:]]
traces=subprocess.check_output(probe,text=True)
inputs=[]
Path('rt').mkdir(exist_ok=True)
for idx,s in enumerate(traces.splitlines()):
    for path in runtime:
        if s.startswith(str(path)+'('):
            name=s.split('(',1)[1][:-1]
            p=Path('rt')/(str(idx)+'-'+name)
            p.write_bytes(subprocess.check_output([ar,'p',path,name]))
            inputs.append(p)
subprocess.run(['aarch64-linux-gnu-ld','-r','--force-group-allocation','--gc-sections','--start-group',*roots,*parts,*archives,*inputs,'--end-group','-o','gles.o'],check=True)
subprocess.run([objcopy,'--keep-global-symbols=exports','--strip-debug','gles.o','pgl-gles.o'],check=True)
target=Path('driver.a')
target.unlink(missing_ok=True)
subprocess.run([ar,'rcsD',target,'pgl-gles.o'],check=True)
print(len(exports),'exports,',len(inputs),'runtime objects')
