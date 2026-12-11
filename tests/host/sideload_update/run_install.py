#!/usr/bin/env python3
"""Production full installer with explicit adoption guards, real FS and ASan."""
from pathlib import Path
import importlib.util, os, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[3]
spec=importlib.util.spec_from_file_location('stage',ROOT/'tests/host/auto_updates/run_stage.py')
stage=importlib.util.module_from_spec(spec);spec.loader.exec_module(stage)
MODES=('success','dirty','extra','bad-package','permissions','future','wrong-id','truncated','legacy-content','legacy-native','legacy-native-future-table','app-success','app-background-old','app-background-new','app-saver-alias','linked','stale-from','wrong-target','downgrade','data-sync','data-close','rollback')
def main():
 with tempfile.TemporaryDirectory(prefix='pinsys-adopt-') as td:
  work=Path(td);source=work/'test.c';binary=work/'test'
  provider=(ROOT/'tests/host/auto_updates/test_stage.c').read_text().split('int main(int argc,char**argv)')[0]
  provider=provider.replace('#include "../../../runtime/libpinsys/pinsys_install.c"','#include "'+str(ROOT/'runtime/libpinsys/pinsys_install.c')+'"')
  provider=provider.replace('void pinsys_busy(void){assert(!"automatic staging must not call a busy hook");}','void pinsys_busy(void){}')
  provider=provider.replace('return strstr(handles[f].path,"/.auto-") && strstr(handles[f].path,which)', 'return strstr(handles[f].path,".new/") && strstr(handles[f].path,which)')
  old='int pinsys_rmtree(uint32_t r,const char*p){(void)r;(void)p;assert(!"automatic staging must not invoke recursive blocking cleanup");return PIN_E_IO;}'
  new='''int pinsys_rmtree(uint32_t r,const char*p){char full[1024];path(full,p);DIR*d=opendir(full);if(!d)return remove(full)?PIN_E_NOENT:0;struct dirent*e;while((e=readdir(d))){if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;char child[512];snprintf(child,sizeof child,"%s/%s",p,e->d_name);int x=pinsys_rmtree(r,child);assert(!x);}closedir(d);return rmdir(full)?PIN_E_IO:0;}'''
  assert old in provider;provider=provider.replace(old,new)
  provider+='''
/* No store bridge takes part in these tests (as in auto_updates/test_stage.c): the full installer also reaches these. */
int pinsys_store_active(void){return -1;}
const char *pinsys_store_url(int i){(void)i;return "";}
int pinsys_bridge_installed(const char *id,const char *title){(void)id;(void)title;return 0;}
int main(int argc,char**argv){assert(argc==3);snprintf(root,sizeof root,"%s",argv[1]);mode=argv[2];
for(int i=0;i<64;i++)handles[i].fd=-1;
abi.size=sizeof abi;abi.abi_major=1;abi.fs_open=h_open;abi.fs_read=h_read;abi.fs_write=h_write;abi.fs_seek=h_seek;abi.fs_sync=h_sync;abi.fs_close=h_close;abi.fs_stat=h_stat;abi.fs_readdir=h_dir;abi.fs_rename=h_rename;abi.fs_remove=h_remove;abi.fs_mkdir=h_mkdir;abi.fs_info=h_info;
if(!strcmp(mode,"linked"))contents("pinstant/games/test.auto.origin.json","{linked}");
if(!strcmp(mode,"rollback"))fail_rename=2;
int from=!strcmp(mode,"stale-from")?2:1,to=!strcmp(mode,"wrong-target")?3:!strcmp(mode,"downgrade")?1:2;
int result=pinsys_install_sideload_update("pinstant/cache/package.zst","test.auto",from,to,0);
int good=!strcmp(mode,"success")||!strcmp(mode,"dirty")||!strcmp(mode,"extra")||!strcmp(mode,"legacy-content")||!strcmp(mode,"legacy-native")||!strcmp(mode,"app-success");
if(good){assert(!result);finish(2);}else{assert(result<0);if(strstr(mode,"data-"))assert(injected);finish(1);}
return 0;}
'''
  source.write_text(provider)
  cmd=[os.environ.get('CC','gcc'),'-O1','-g','-Wall','-Wextra','-Werror','-Wno-format-truncation','-Wno-misleading-indentation','-Wno-unused-function','-fsanitize=address,undefined','-ffunction-sections','-fdata-sections','-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/libpinsys'),str(source)]
  cmd += [str(ROOT/'runtime/libpinsys'/n) for n in ('json.c','sha256.c','tar.c','zstddeclib.c')]
  cmd += ['-fno-pie','-no-pie','-Wl,--gc-sections','-o',str(binary)]
  subprocess.run(cmd,check=True)
  for mode in MODES:
   folder=work/mode;stage.fixture(folder,mode)
   subprocess.run([str(binary),str(folder),mode],check=True)
if __name__=='__main__':main()
