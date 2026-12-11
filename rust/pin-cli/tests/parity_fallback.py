#!/usr/bin/env python3
"""Prove command help is native and the explicit one-release fallback remains exact. MIT."""
import argparse,os,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def main():
    ap=argparse.ArgumentParser(__doc__);ap.add_argument('--binary',type=Path,default=ROOT/'rust/pin-cli/target/debug/pin.exe');a=ap.parse_args();binary=str(a.binary.resolve())
    env=dict(os.environ,PINSTANT_SDK=str(ROOT),PIN_REQUIRE_NATIVE='1',PIN_PYTHON='not-a-python-executable-parity-fixture')
    env.pop('PIN_PY',None)
    roots='doctor new build package art vendor run publish stores check sdk shaders add remove update libs search info lib'.split()
    cases=[[],['ctl'],['pub'],['pkg'],['bootdrive']]+[[n] for n in roots]
    for args in cases:
        r=subprocess.run([binary]+args+['--help'],env=env,capture_output=True,timeout=10);assert r.returncode==0,(args,r.stdout,r.stderr)
    print(f'{len(cases)} command-help routes work with unavailable Python and native-only mode')
    env.pop('PIN_REQUIRE_NATIVE');env.update(PIN_PY='1',PIN_PYTHON=sys.executable)
    for args,script in [(['--help'],'tools/pin.py'),(['--version'],'tools/pin.py'),(['ctl','--help'],'tools/pinctl/pinctl.py'),(['pub','--help'],'tools/pinpub/pinpub.py'),(['pkg','--help'],'tools/pinpkg/pinpkg.py'),(['bootdrive','--help'],'tools/mkbootdrive/mkbootdrive.py'),(['abi-check','--help'],'tools/abi-check/abi_check.py')]:
        sub=args if script=='tools/pin.py' else args[1:]
        observed=[]
        for command in [[sys.executable,str(ROOT/script)]+sub,[binary]+args]:
            r=subprocess.run(command,env=env,capture_output=True,timeout=20);observed.append((r.returncode,r.stdout.replace(b'\r\n',b'\n'),r.stderr.replace(b'\r\n',b'\n')))
        assert observed[0]==observed[1],(args,observed)
    print('7 explicit Python fallback routes match reference output/exit')
    env['PIN_REQUIRE_NATIVE']='1';r=subprocess.run([binary,'--version'],env=env,capture_output=True);assert r.returncode==2 and b'conflicts' in r.stderr
    print('conflicting native-only/fallback flags rejected')
if __name__=='__main__':main()
