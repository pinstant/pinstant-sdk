#!/usr/bin/env python3
"""Build a screen saver with real SDK pgl/HTTP/TLS on Windows or POSIX. MIT."""
from pathlib import Path
import concurrent.futures, os, subprocess, sys, shlex
HERE=Path(__file__).resolve().parent
SDK=HERE.parents[3]
def build(name):
    app=HERE.parents[1]/name
    out=HERE/'build'/sys.platform/name
    out.mkdir(parents=True,exist_ok=True)
    flags=['-O2','-g','-w','-D_CRT_SECURE_NO_WARNINGS','-DSS_HOST','-D_USE_MATH_DEFINES','-ffunction-sections','-fdata-sections']
    for inc in [HERE/'inc',SDK/'include',SDK/'runtime/pgl',HERE.parent,app/'src',SDK/'runtime/libpinsys',SDK/'runtime/libpinshell',SDK/'runtime/libpinhttp',SDK/'runtime/mbedtls/include',SDK/'runtime/mbedtls/pin']:
        flags+=['-I',str(inc)]
    srcs=[HERE/'host.c',HERE/'pglb_host.c',HERE.parent/'ss.c',SDK/'runtime/pgl/pgl.c']+list((app/'src').glob('*.c'))
    if name=='artshow':
        flags+=['-DSS_HTTPS','-DMBEDTLS_CONFIG_FILE="mbedtls_config_pin.h"']
        srcs+=list((SDK/'runtime/mbedtls/library').glob('*.c'))
        srcs+=list((SDK/'runtime/libpinhttp').glob('*.c'))
        srcs+=list((SDK/'runtime/libpinsys').glob('*.c'))
    cc=os.environ.get('CC','clang')
    flags+=shlex.split(os.environ.get('SS_CFLAGS',''))
    def compile(s):
        obj=out/(s.parent.name+'_'+s.name+'.o')
        subprocess.run([cc,*flags,'-c',str(s),'-o',str(obj)],check=True)
        return str(obj)
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        objs=list(pool.map(compile,srcs))
    exe=out/('saver.exe' if os.name=='nt' else 'saver')
    subprocess.run([cc,*shlex.split(os.environ.get('SS_CFLAGS','')),*objs,'-o',str(exe),*(['-lws2_32'] if os.name=='nt' else ['-lm','-Wl,--gc-sections'])],check=True)
    return exe
if __name__=='__main__': print(build(sys.argv[1]))

