from pathlib import Path
import sys,json,shutil,subprocess
sdk=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve()
stage=out/"stage"
stage.mkdir(parents=True,exist_ok=True)
sys.path[:0]=[str(sdk/"tools"),str(sdk/"tools/pinpkg")]
import pin,pinpkg
p=Path('store')
m=json.loads((p/"manifest.json").read_text())
for f in ['game.elf','uzdoom.pk3','game_support.pk3']:
    shutil.copyfile((p if f=='game.elf' else Path('native'))/f,stage/f)
pin.check_elf(str(stage/"game.elf"))
lic=stage/"licenses";lic.mkdir(exist_ok=True)
for f in [Path('src/LICENSE'),Path('src/branding/BRANDING-LICENSE.md'),sdk/'runtime/pgl-gles/MESA-LICENSE.rst',sdk/'prebuilt/pgl-gles/debian-gcc-11-copyright.txt',sdk/'ports/doom/src/opl/Nuked-OPL3-LGPL-2.1.txt',sdk/'ports/doom/src/opl/chocolate-doom.UPSTREAM',sdk/'ports/doom/src/opl/nukeykt.UPSTREAM']:
    shutil.copyfile(f,lic/f.name)
shutil.copyfile("SDL/LICENSE.txt",lic/"SDL.txt")
if (p/'NOTICE').exists():shutil.copyfile(p/'NOTICE',lic/'NOTICE')
for sub,filename in [
     ("CONTRIBUTORS","CONTRIBUTORS"),
     ("libraries/bzip2/LICENSE","bzip2.txt"),
     ("libraries/abseil/LICENSE","abseil.txt"),
     ("libraries/webp/COPYING","webp.txt"),
     ("libraries/webp/PATENTS","webp-patents.txt"),
     ("src/utility/trex/LICENSE","trex.txt"),
     ("src/common/thirdparty/harfbuzz-7.3.0/COPYING","harfbuzz.txt"),
     ("src/common/thirdparty/freetype-2.13.3/docs/FTL.TXT","freetype.txt")]:
    shutil.copyfile(Path("src")/sub,lic/filename)
shutil.copyfile(sdk/"LICENSE",lic/"pinstant-sdk.txt")
subprocess.run([sys.executable,str(p/'art.py'),str(stage/'media')],check=True)
(stage/'manifest.json').write_text(json.dumps(m,indent=2)+'\n')
print(pinpkg.validate_manifest(m,str(stage)))
pkg,meta=pinpkg.build_package(str(stage),str(out))
(out/'listing.json').write_text(json.dumps(meta,indent=2)+'\n')
print(pkg)
