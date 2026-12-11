"""Real compiler regression: argument changes invalidate all cached objects. MIT."""
import argparse, json, os, struct, subprocess, sys, tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
def note(path):
    data=path.read_bytes()
    off=struct.unpack_from('<Q',data,40)[0]
    count,strings=struct.unpack_from('<HH',data,60)
    sections=[struct.unpack_from('<IIQQQQIIQQ',data,off+i*64) for i in range(count)]
    names=data[sections[strings][4]:sections[strings][4]+sections[strings][5]]
    section=next(s for s in sections if names[s[0]:].split(b'\0',1)[0]==b'.note.pinstant')
    return struct.unpack_from('<IIII',data,section[4]+24)
def main():
    ap=argparse.ArgumentParser();ap.add_argument('--binary',type=Path,required=True);args=ap.parse_args()
    env=dict(os.environ,PINSTANT_SDK=str(ROOT))
    for command in [[sys.executable,str(ROOT/'tools/pin.py')],[str(args.binary.resolve())]]:
        with tempfile.TemporaryDirectory(prefix='note-cache-') as temp:
            project=Path(temp)/'game'
            def run(arguments):
                r=subprocess.run(command+arguments,env=env,capture_output=True,timeout=300)
                assert r.returncode==0,(r.stdout.decode(errors='replace'),r.stderr.decode(errors='replace'))
                return r.stdout
            run(['new','org.test.notecache',str(project)])
            manifest=project/'pin.json'; config=json.loads(manifest.read_text())
            config['build'].update(stack_size=1048576,abi_min_minor=0)
            manifest.write_text(json.dumps(config));stamp=manifest.stat().st_mtime_ns
            run(['build',str(project)])
            elf=project/'build/pkg/game.elf'; first=note(elf)
            obj=next((project/'build').rglob('_pin_note.o'))
            objects=[p for p in (project/'build').rglob('*.o') if p.name!='_pin_note.o']
            assert objects
            initial={p:p.stat().st_mtime_ns for p in [obj]+objects}
            run(['build',str(project)])
            assert initial=={p:p.stat().st_mtime_ns for p in initial},'unchanged build recompiled'
            config['build'].update(stack_size=2097152)
            del config['build']['abi_min_minor']
            # Preserve dependency times: the compiler command alone must invalidate.
            manifest.write_text(json.dumps(config));os.utime(manifest,ns=(stamp,stamp))
            run(['build',str(project)])
            second=note(elf)
            assert first[1]==1216 and first[2]==1048576,first
            assert second[1]==1216 and second[2]==2097152,second
            assert obj.stat().st_mtime_ns!=initial[obj]
            assert all(p.stat().st_mtime_ns==initial[p] for p in objects)
            before={p:p.stat().st_mtime_ns for p in objects}
            config['build'].setdefault('cflags',[]).append('-DNOTE_CACHE_REGRESSION=1')
            manifest.write_text(json.dumps(config));os.utime(manifest,ns=(stamp,stamp))
            run(['build',str(project)])
            assert all(p.stat().st_mtime_ns!=before[p] for p in objects),'source compile flags were ignored'
            print(command[0]+': ELF note flags, source flags, unchanged cache reuse passed')
if __name__=='__main__':main()
