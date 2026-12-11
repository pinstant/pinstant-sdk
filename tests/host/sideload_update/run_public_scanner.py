#!/usr/bin/env python3
"""Replay real manual update with the actual target scanner (old vs fixed).

External fixture: games/<id> tree,target.tar.zst,target-manifest.json,
baseline-install.c. Package data remain outside Git. No network/Pi operations.
"""
from pathlib import Path
import hashlib,json,os,shutil,subprocess,sys,tempfile
ROOT=Path(__file__).resolve().parents[3]
def main():
 fixture=Path(sys.argv[1]);target=json.loads((fixture/'target-manifest.json').read_text());gid=target['id'];to=target['version']
 with tempfile.TemporaryDirectory(prefix='pin-public-target-scan-')as td:
  work=Path(td);scanner=work/'target_scan.c'
  stdio=(ROOT/'runtime/libc/stdio.c').read_text();scanner.write_text('#include <stdio.h>\n#include <stdlib.h>\n#include <stdint.h>\n#include <string.h>\n#include <stdarg.h>\n#include <ctype.h>\n#define sscanf target_sscanf\n#define fscanf target_fscanf\n#if defined(__GNUC__) && !defined(__clang__)\n#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"\n#endif\n'+stdio[stdio.index('struct src {'):])
  for kind in ('baseline','fixed'):
   card=work/kind;game=card/'pinstant/games'/gid;shutil.copytree(fixture/'games'/gid,game);from_v=json.loads((game/'manifest.json').read_text())['version']
   old_hashes={p.relative_to(game).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()for p in game.rglob('*')if p.is_file()}
   cache=card/'pinstant/cache';cache.mkdir(parents=True);shutil.copy2(fixture/'target.tar.zst',cache/'package.zst')
   save=card/'pinstant/saves'/gid;save.mkdir(parents=True);(save/'save.txt').write_bytes(b'KEEP SAVE')
   source=work/(kind+'.c');binary=work/(kind+'-test')
   install=fixture/'baseline-install.c'if kind=='baseline'else ROOT/'runtime/libpinsys/pinsys_install.c'
   provider=(ROOT/'tests/host/auto_updates/test_stage.c').read_text().split('int main(int argc,char**argv)')[0]
   provider=provider.replace('#include "../../../runtime/libpinsys/pinsys_install.c"','int target_sscanf(const char*,const char*,...);\n#define sscanf target_sscanf\n#include "'+str(install)+'"\n#undef sscanf')
   provider=provider.replace('void pinsys_busy(void){assert(!"automatic staging must not call a busy hook");}','void pinsys_busy(void){}')
   old='int pinsys_rmtree(uint32_t r,const char*p){(void)r;(void)p;assert(!"automatic staging must not invoke recursive blocking cleanup");return PIN_E_IO;}'
   new='''int pinsys_rmtree(uint32_t r,const char*p){char full[1024];path(full,p);DIR*d=opendir(full);if(!d)return remove(full)?PIN_E_NOENT:0;struct dirent*e;while((e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;char child[512];snprintf(child,sizeof child,"%s/%s",p,e->d_name);int x=pinsys_rmtree(r,child);assert(!x);}closedir(d);return rmdir(full)?PIN_E_IO:0;}'''
   assert old in provider;provider=provider.replace(old,new)
   provider+='''
int main(int argc,char**argv){assert(argc==6);snprintf(root,sizeof root,"%s",argv[1]);mode="public-target";
for(int i=0;i<64;i++)handles[i].fd=-1;
abi.size=sizeof abi;abi.abi_major=1;abi.fs_open=h_open;abi.fs_read=h_read;abi.fs_write=h_write;abi.fs_seek=h_seek;abi.fs_sync=h_sync;abi.fs_close=h_close;abi.fs_stat=h_stat;abi.fs_readdir=h_dir;abi.fs_rename=h_rename;abi.fs_remove=h_remove;abi.fs_mkdir=h_mkdir;abi.fs_info=h_info;
int result=pinsys_install_sideload_update("pinstant/cache/package.zst",argv[2],atoi(argv[3]),atoi(argv[4]),0);
if(atoi(argv[5]))assert(result==PINSYS_E_VERIFY);else assert(!result);
for(int i=0;i<64;i++)assert(handles[i].fd==-1&&!handles[i].dir);
printf("actual target scanner manual update result %d PASS\\n",result);return 0;}
'''
   source.write_text(provider)
   cmd=[os.environ.get('CC','gcc'),'-O1','-g','-Wall','-Wextra','-Werror','-Wno-format-truncation','-Wno-misleading-indentation','-Wno-unused-function','-fsanitize=address,undefined','-ffunction-sections','-fdata-sections','-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/libpinsys'),str(source),str(scanner)]
   cmd +=[str(ROOT/'runtime/libpinsys'/n)for n in ('json.c','sha256.c','tar.c','zstddeclib.c')]
   cmd+=['-fno-pie','-no-pie','-Wl,--gc-sections','-o',str(binary)]
   subprocess.run(cmd,check=True);subprocess.run([str(binary),str(card),gid,str(from_v),str(to),'1'if kind=='baseline'else'0'],check=True)
   if kind=='baseline':assert {p.relative_to(game).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()for p in game.rglob('*')if p.is_file()}==old_hashes
   else:
    assert json.loads((game/'manifest.json').read_text())['version']==to
    for f in target['files']:
     data=(game/f['path']).read_bytes();assert len(data)==f['size']and hashlib.sha256(data).hexdigest()==f['sha256']
   assert(save/'save.txt').read_bytes()==b'KEEP SAVE'
   print(f'{gid}: {kind} target-scanner replay, persisted hashes and saves PASS')
if __name__=='__main__':main()
