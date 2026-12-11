#!/usr/bin/env python3
"""Test production installed-art content identities and retention."""
from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parents[2]
s=(root/'runtime/libpinshell/shell_core.c').read_text()
def block(a,b):return s[s.index(a):s.index(b,s.index(a))]
code=r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pinstant/pin_shell.h>
#define PINSYS_MAX_TAGS 24
static int checks;
"""
code+=block('typedef struct {\n    struct pin_app_info info;', 'static void apps_free')
code+=block('static uint64_t art_hash_text(', 'static int media_path_ok')
code+=r"""
static void check(int ok,const char*why){checks++;if(!ok){fprintf(stderr,"FAIL: %s\n",why);exit(1);}}
int main(void){
 app_t old[1]={0},next[1]={0};apps=old;n_apps=1;
 strcpy(old[0].info.id,"test.game");strcpy(next[0].info.id,"test.game");
 strcpy(old[0].media[4],"media/cover.png");strcpy(next[0].media[4],"media/cover.png");
 old[0].info.version=1;next[0].info.version=2;
 old[0].art_hash[4]=next[0].art_hash[4]=art_hash_text("same file SHA256");
 old[0].art[4]=malloc(4);old[0].art_w[4]=old[0].art_h[4]=1;
 uint32_t *saved=old[0].art[4];
 check(app_art_revision(&old[0],4)==app_art_revision(&next[0],4),"version-only update leaves content key unchanged");
 retain_app_art(next,1);
 check(next[0].art[4]==saved && !old[0].art[4],"unchanged art retained, ownership transferred");
 free(next[0].art[4]);next[0].art[4]=0;
 old[0].art[4]=malloc(4);next[0].art_hash[4]=art_hash_text("different SHA256");
 retain_app_art(next,1);check(!next[0].art[4] && old[0].art[4],"changed asset invalidated");free(old[0].art[4]);old[0].art[4]=0;
 old[0].art_hash[4]=next[0].art_hash[4]=0;
 check(app_art_revision(&old[0],4)!=app_art_revision(&next[0],4),"legacy no-hash package updates invalidate conservatively");
 check(app_art_revision(&next[0],0)==0,"missing asset");
 old[0].art[0]=malloc(4);old[0].art_w[0]=8192;old[0].art_h[0]=8192;
 old[0].art[4]=malloc(4);old[0].art_w[4]=old[0].art_h[4]=1;
 trim_app_art(0,4);check(!old[0].art[0]&&old[0].art[4],"bounded decoded LRU retains requested pixels");free(old[0].art[4]);
 printf("Installed art identities: %d checks passed\n",checks);return 0;
}
"""
out=root/'build/host-art-identity';out.mkdir(parents=True,exist_ok=True)
c=out/'test.c';c.write_text(code);exe=out/('test.exe' if sys.platform=='win32' else 'test')
subprocess.run(['clang','-std=c11','-I'+str(root/'include'),str(c),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)
