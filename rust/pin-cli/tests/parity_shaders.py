#!/usr/bin/env python3
"""PGL shader generator parity on real captures and mutated failure fixtures. MIT."""
import argparse,os,subprocess,sys,shutil,tempfile,difflib
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def main():
    ap=argparse.ArgumentParser(__doc__);ap.add_argument('--binary',type=Path,default=ROOT/'rust/pin-cli/target/debug/pin.exe');args=ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='shader-parity-') as tmp:
        sdk=Path(tmp);source=ROOT/'tools/shaders/pgl';dest=sdk/'tools/shaders/pgl';shutil.copytree(source,dest);(sdk/'runtime/v3d').mkdir(parents=True)
        out=sdk/'runtime/v3d/pgl_shaders.h';env=dict(os.environ,PINSTANT_SDK=str(sdk),PIN_REQUIRE_NATIVE='1')
        cases=[None,('pgl_mesa_dump.txt','PGL MESA_REV 2e34725b845a','PGL MESA_REV native-parity'),('pgl_mesa_dump.txt','QUNIFORM_VIEWPORT_X_SCALE','QUNIFORM_NOT_MAPPED'),('pgl_mesa_dump.txt','value=0x000ad00f','value=0x000ad00e'),('pgl_v3dv_shaders_dump.txt','0x3c403186bb800000','0x3c403186bb800001'),('v3d_packet.xml','Texture base pointer','Native texture pointer'),('pgl_v3dv_cl_dump.txt','Fragment shader does Z writes: 0','Fragment shader does Z writes: 1'),('pgl_mesa_dump.txt','PGL SAMPLER','PGL NO_SAMPLER'),('pgl_mesa_dump.txt','PGL PIPELINE_BEGIN 0 TEX','PGL PIPELINE_BEGIN 0 MISSING')]
        for case in cases:
            for p in ['pgl_mesa_dump.txt','pgl_v3dv_shaders_dump.txt','pgl_v3dv_cl_dump.txt','v3d_packet.xml']:shutil.copyfile(source/p,dest/p)
            if case:
                path=dest/case[0];text=path.read_text();assert case[1] in text,case;path.write_text(text.replace(case[1],case[2]))
            results=[]
            for command in [[sys.executable,str(ROOT/'tools/shaders/pgl/gen_pgl_shaders.py'),'--dir',str(dest),'-o',str(out)],[str(args.binary.resolve()),'shaders']]:
                out.unlink(missing_ok=True);r=subprocess.run(command,env=env,capture_output=True,timeout=30);results.append((r.returncode,r.stdout.replace(b'\r\n',b'\n'),r.stderr.replace(b'\r\n',b'\n'),out.read_bytes() if out.exists() else None))
            if results[0]!=results[1]:
                if results[0][3] and results[1][3]:print('\n'.join(list(difflib.unified_diff(results[0][3].decode().splitlines(),results[1][3].decode().splitlines()))[:80]))
                raise AssertionError((case,[(a,b,c,len(d) if d else d) for a,b,c,d in results]))
        print(f'{len(cases)} real/mutated PGL capture byte/output/error parity cases passed')
if __name__=='__main__':main()
