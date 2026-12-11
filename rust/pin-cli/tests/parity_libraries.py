#!/usr/bin/env python3
"""Local dependency resolution and source-library author parity. MIT."""
import json, os, shutil, subprocess, sys, tempfile, tarfile, io
import zstandard
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
COMMANDS=[[sys.executable,str(ROOT/'tools/pin.py')],[os.environ.get('PIN_TEST_BINARY',str(ROOT/'rust/pin-cli/target/debug/pin.exe'))]]
def main():
    with tempfile.TemporaryDirectory(prefix='libs-parity-') as tmp:
        base=Path(tmp); lib=base/'sample'; game=base/'game'
        env=dict(os.environ,PINSTANT_SDK=str(ROOT),PIN_HOME=str(base/'home'))
        results=[]
        for command in COMMANDS:
            if lib.exists():shutil.rmtree(lib)
            r=subprocess.run(command+['lib','new','sample',str(lib)],capture_output=True,env=env)
            assert r.returncode==0,(r.stdout,r.stderr)
            results.append(({str(p.relative_to(lib)):p.read_bytes() for p in lib.rglob('*') if p.is_file()},r.stdout.replace(b'\r\n',b'\n'),r.stderr))
        assert results[0]==results[1],results
        print('library scaffold bytes/output parity passed')
        subprocess.run(COMMANDS[0]+['new','org.test.libs',str(game)],check=True,capture_output=True,env=env)
        original=(game/'pin.json').read_bytes()
        sequences=[['add','sample','--path',str(lib),'--dir',str(game)],['libs','--dir',str(game)],['libs','--tree','--dir',str(game)],['update','--dir',str(game)],['remove','sample','--dir',str(game)],['libs','--dir',str(game)]]
        observed=[]
        for command in COMMANDS:
            (game/'pin.json').write_bytes(original)
            (game/'pin.lock').unlink(missing_ok=True)
            runs=[]
            for args in sequences:
                r=subprocess.run(command+args,capture_output=True,env=env,timeout=30)
                runs.append((r.returncode,r.stdout.replace(b'\r\n',b'\n'),r.stderr.replace(b'\r\n',b'\n'),json.loads((game/'pin.json').read_text()),json.loads((game/'pin.lock').read_text()) if (game/'pin.lock').exists() else None))
            observed.append(runs)
        for args,a,b in zip(sequences,*observed):
            assert a==b,(args,a,b)
        print('local dependency add/list/tree/update/remove parity passed')
        archives=[]
        for command in COMMANDS:
            r=subprocess.run(command+['lib','package','ignored',str(lib)],capture_output=True,env=env,timeout=60)
            assert r.returncode==0,(r.stdout,r.stderr)
            with zstandard.ZstdDecompressor().stream_reader(next((lib/'dist').glob('*.tar.zst')).open('rb')) as z:
                archives.append(z.read())
        assert archives[0]==archives[1],[(m.name,m.size) for m in tarfile.open(fileobj=io.BytesIO(archives[0]))]
        print('source library decompressed USTAR byte parity passed')
        r=subprocess.run(COMMANDS[1]+['lib','test','--',str(lib)],capture_output=True,env=env,timeout=120)
        # argparse's author interface treats the first optional positional as NAME even for test.
        if r.returncode:
            r=subprocess.run(COMMANDS[1]+['lib','test','ignored',str(lib)],capture_output=True,env=env,timeout=120)
        assert r.returncode==0,(r.stdout,r.stderr)
        assert (lib/'build/pin-lib-test/build/pkg/game.elf').is_file()
        assert (lib/'build/pin-lib-test/build/pkg/licenses/sample/LICENSE').is_file()
        print('native library compile/link/ELF/license smoke passed')
if __name__=='__main__':main()
