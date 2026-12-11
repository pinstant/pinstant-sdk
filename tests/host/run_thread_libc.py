"""Instrument real SDK sources, prefix only their symbols, link a pthread host."""
from pathlib import Path
import os, subprocess, tempfile, shlex
SDK=Path(__file__).resolve().parents[2]
cc=shlex.split(os.environ.get('CC','cc'))
def run(args,**kw): return subprocess.run([str(x) for x in args],check=True,**kw)
with tempfile.TemporaryDirectory(prefix='pin-thread-libc-') as tmp:
    w=Path(tmp);(w/'next').mkdir();(w/'next/limits.h').touch()
    gccinc=subprocess.check_output(cc+['-print-file-name=include'],text=True).strip()
    sources=['runtime/libc/stdlib.c','runtime/libc/string.c','runtime/libpinthread/libc_threads.c']
    objects=[]
    for i,source in enumerate(sources):
        obj=w/f'part{i}.o';objects.append(obj)
        run(cc+['-std=c11','-O1','-g','-fsanitize=address,undefined','-fno-builtin','-ffreestanding',
            '-ffunction-sections','-fdata-sections','-nostdinc','-isystem',gccinc,'-idirafter',w/'next',
            '-I',SDK/'runtime/libc/include','-I',SDK/'include','-Wall','-Wextra','-Werror',
            '-c',SDK/source,'-o',obj])
    names={'__pin_heap_init'}
    for obj in objects:
        for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines():
            if line.strip(): names.add(line.split()[-1])
    mapping=w/'symbols.map'
    mapping.write_text(''.join(f'{name} pin_{name}\n' for name in sorted(names)))
    for obj in objects:run(['objcopy','--redefine-syms='+str(mapping),obj])
    exe=w/'test-thread-libc'
    run(cc+['-std=c11','-O1','-g','-fsanitize=address,undefined','-pthread','-Wall','-Wextra','-Werror',
        '-I',SDK/'include',SDK/'tests/host/test_thread_libc.c',*objects,'-Wl,--gc-sections','-o',exe])
    run([exe])
