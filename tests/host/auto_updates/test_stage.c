#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <pinstant/pin.h>
#include <pinstant/pinsys.h>
#include "pinsys_int.h"
// Use the actual production implementation, including its recovery state.
#include "../../../runtime/libpinsys/pinsys_install.c"
static char root[512];static int removes,renames,fail_rename,fail_rollback,stat_io;
static const char *mode="provider";static int injected;
static struct {int fd;DIR *dir;char path[512];uint32_t flags;} handles[64];
static struct pin_abi abi;const struct pin_abi *__pin_abi=&abi;
uint32_t pinsys_apps_changed;
static void path(char out[1024],const char *relative){assert(relative&&strncmp(relative,"/",1)&&!strstr(relative,".."));int n=snprintf(out,1024,"%s/%s",root,relative);assert(n<1024);}
static int h_open(uint32_t r,const char*p,uint32_t flags){
    assert(r==PIN_ROOT_CARD);char full[1024];path(full,p);int i=0;while(i<64&&(handles[i].fd>=0||handles[i].dir))i++;assert(i<64);
    snprintf(handles[i].path,sizeof handles[i].path,"%s",p);handles[i].flags=flags;
    if(flags&PIN_O_DIRECTORY){handles[i].dir=opendir(full);return handles[i].dir?i:PIN_E_NOENT;}
    int f=(flags&PIN_O_WRITE)?O_RDWR:O_RDONLY;if(flags&PIN_O_CREATE)f|=O_CREAT;if(flags&PIN_O_TRUNC)f|=O_TRUNC;
    handles[i].fd=open(full,f,0600);return handles[i].fd<0?PIN_E_NOENT:i;
}
static int64_t h_read(int f,void*b,uint64_t n){return read(handles[f].fd,b,n);}
static int64_t h_write(int f,const void*b,uint64_t n){
 assert(n<=AUTO_MANIFEST_MAX);
 if(!strcmp(mode,"partial")&&strstr(handles[f].path,"/.auto-")&&n>17)n=17;
 return write(handles[f].fd,b,n);
}
static int64_t h_seek(int f,int64_t o,int w){return lseek(handles[f].fd,o,w);}
static int fault_file(int f,const char *which){
 return strstr(handles[f].path,"/.auto-") && strstr(handles[f].path,which) && (handles[f].flags&PIN_O_WRITE);
}
static int h_sync(int f){
 if((!strcmp(mode,"data-sync")&&fault_file(f,"data.bin"))||(!strcmp(mode,"manifest-sync")&&fault_file(f,"manifest.json"))){injected++;return PIN_E_IO;}
 return fsync(handles[f].fd);
}
static int h_close(int f){int fail=(!strcmp(mode,"data-close")&&fault_file(f,"data.bin"))||(!strcmp(mode,"manifest-close")&&fault_file(f,"manifest.json"));if(fail)injected++;if(handles[f].dir){closedir(handles[f].dir);handles[f].dir=0;}else{close(handles[f].fd);handles[f].fd=-1;}return fail?PIN_E_IO:0;}
static int h_stat(uint32_t r,const char*p,struct pin_stat*out){
    assert(r==PIN_ROOT_CARD);if(stat_io&&!strcmp(p,"pinstant/games/test.auto"))return PIN_E_IO;char full[1024];path(full,p);struct stat s;if(stat(full,&s))return PIN_E_NOENT;
    *out=(struct pin_stat){.size=s.st_size,.type=S_ISDIR(s.st_mode)?PIN_FT_DIR:PIN_FT_FILE};return 0;
}
static int h_dir(int f,struct pin_dirent*out){struct dirent*e;do{e=readdir(handles[f].dir);}while(e&&(!strcmp(e->d_name,".")||!strcmp(e->d_name,"..")));if(!e)return 0;memset(out,0,sizeof *out);snprintf(out->name,sizeof out->name,"%s",e->d_name);out->type=e->d_type==DT_DIR?PIN_FT_DIR:PIN_FT_FILE;return 1;}
static int h_rename(uint32_t r,const char*a,const char*b){
    assert(r==PIN_ROOT_CARD);renames++;if(renames==fail_rename||(fail_rollback&&renames==fail_rename+1))return PIN_E_IO;
    char x[1024],y[1024];path(x,a);path(y,b);return rename(x,y)?PIN_E_IO:0;
}
static int h_remove(uint32_t r,const char*p){assert(r==PIN_ROOT_CARD&&p[0]);char full[1024];path(full,p);removes++;return remove(full)?PIN_E_IO:0;}
static int h_mkdir(uint32_t r,const char*p){assert(r==PIN_ROOT_CARD);char full[1024];path(full,p);return mkdir(full,0700)?(errno==EEXIST?0:PIN_E_IO):0;}
static int h_info(uint32_t r,struct pin_fs_info*out){assert(r==PIN_ROOT_CARD);memset(out,0,sizeof *out);out->free_bytes=64u<<20;return 0;}
uint64_t pin_time_us(void){static uint64_t t=100000;return ++t;}
void pin_log(const char *format,...){(void)format;}
int pinsys_fail(int code,const char *format,...){(void)format;return code;}
/* No store bridge takes part in these tests: nothing came from one. */
const char *pinsys_bridge_url_id(const char *url){(void)url;return 0;}
int pinsys_bridge_package_check(const char *raw,size_t len,const char *const *paths,int npaths,char *title,size_t cap){(void)raw;(void)len;(void)paths;(void)npaths;(void)title;(void)cap;return 0;}
int pinsys_bridged_item_check(const char *bridge,const char *raw,size_t len,const char *const *paths,int npaths){(void)bridge;(void)raw;(void)len;(void)paths;(void)npaths;return 0;}
int pinsys_store_find(const char *store_id,const char *url){(void)store_id;(void)url;return -1;}
#ifndef main   /* test_controller.c includes this file and has its own origin record */
int pinsys_game_origin_info(const char *id,char sid[40],char url[128]){(void)id;sid[0]=0;url[0]=0;return PIN_E_NOENT;}
#endif
void pinsys_busy(void){assert(!"automatic staging must not call a busy hook");}
void *pinsys_read_file(uint32_t r,const char*p,size_t*n){struct pin_stat st;if(h_stat(r,p,&st))return 0;int fd=h_open(r,p,PIN_O_READ);if(fd<0)return 0;char*data=malloc(st.size+1);assert(data);int64_t got=h_read(fd,data,st.size);h_close(fd);if(got!=(int64_t)st.size){free(data);return 0;}data[st.size]=0;*n=st.size;return data;}
int pinsys_card_mkdirs(const char *p){char copy[512];snprintf(copy,sizeof copy,"%s",p);for(char*s=copy;*s;s++)if(*s=='/'){*s=0;int r=h_mkdir(PIN_ROOT_CARD,copy);*s='/';if(r)return r;}return 0;}
int pinsys_mkdirs(uint32_t r,const char *p){assert(r==PIN_ROOT_CARD);return pinsys_card_mkdirs(p);}
int pinsys_card_write(const char*p,const void*b,size_t n){pinsys_card_mkdirs(p);char temporary[512];snprintf(temporary,sizeof temporary,"%s.pin-tmp",p);int fd=h_open(PIN_ROOT_CARD,temporary,PIN_O_WRITE|PIN_O_CREATE|PIN_O_TRUNC);if(fd<0)return fd;int64_t got=h_write(fd,b,n);h_sync(fd);h_close(fd);if(got!=(int64_t)n)return PIN_E_IO;char x[1024],y[1024];path(x,temporary);path(y,p);return rename(x,y)?PIN_E_IO:0;}
int pinsys_write_file(uint32_t r,const char*p,const void*b,size_t n){assert(r==PIN_ROOT_CARD);return pinsys_card_write(p,b,n);}
int pinsys_rmtree(uint32_t r,const char*p){(void)r;(void)p;assert(!"automatic staging must not invoke recursive blocking cleanup");return PIN_E_IO;}
static void recover(void){for(int i=0;i<10000;i++){int r=pinsys_auto_recover_step();assert(r>=0);if(r==1)return;}assert(0);}
static void trust(struct pinsys_auto_stage*j){size_t n;char*raw=pinsys_read_file(PIN_ROOT_CARD,"pinstant/cache/origin.json",&n);assert(raw);assert(!pinsys_auto_stage_trust(j,raw));free(raw);}
static struct pinsys_auto_stage *base(void){struct pinsys_auto_stage*j=pinsys_auto_stage_open("test.auto",1);assert(j);trust(j);for(int i=0;i<10000;i++){int r=pinsys_auto_stage_step(j);assert(r>=0);if(r==1)return j;}assert(0);return 0;}
static void contents(const char *p,const char *text){int fd=h_open(PIN_ROOT_CARD,p,PIN_O_WRITE|PIN_O_CREATE|PIN_O_TRUNC);assert(fd>=0);assert(h_write(fd,text,strlen(text))==(int64_t)strlen(text));h_close(fd);}
static void copy_file(const char *a,const char *b){size_t n;char *text=pinsys_read_file(PIN_ROOT_CARD,a,&n);assert(text);int fd=h_open(PIN_ROOT_CARD,b,PIN_O_WRITE|PIN_O_CREATE|PIN_O_TRUNC);assert(fd>=0);assert(h_write(fd,text,n)==(int64_t)n);h_close(fd);free(text);}
static int recover_error(void){for(int i=0;i<20000;i++){int r=pinsys_auto_recover_step();if(r<0){for(int k=0;k<4;k++)assert(pinsys_auto_recover_step()==r);return r;}assert(!r);}assert(0);return 0;}
static void finish(int version){
 assert(pinsys_installed_version("test.auto")==version);
 size_t n;char *save=pinsys_read_file(PIN_ROOT_CARD,"pinstant/saves/test.auto/save.txt",&n);assert(save&&n==9&&!memcmp(save,"KEEP SAVE",9));free(save);
 for(int i=0;i<64;i++)assert(handles[i].fd==-1&&!handles[i].dir);
 printf("%s: unchanged saves, closed handles, installed v%d PASS\n",mode,version);
}
int main(int argc,char**argv){
 assert(argc==3);snprintf(root,sizeof root,"%s",argv[1]);mode=argv[2];
 for(int i=0;i<64;i++)handles[i].fd=-1;
 abi.size=sizeof abi;abi.abi_major=1;abi.fs_open=h_open;abi.fs_read=h_read;abi.fs_write=h_write;abi.fs_seek=h_seek;abi.fs_sync=h_sync;abi.fs_close=h_close;abi.fs_stat=h_stat;abi.fs_readdir=h_dir;abi.fs_rename=h_rename;abi.fs_remove=h_remove;abi.fs_mkdir=h_mkdir;abi.fs_info=h_info;
 if(!strcmp(mode,"empty")){for(int i=0;i<10;i++)assert(pinsys_auto_recover_step()==1);assert(!removes);finish(1);return 0;}
 if(!strcmp(mode,"bad-journal")){for(int i=0;i<5;i++)assert(pinsys_auto_recover_step()==PINSYS_E_FORMAT);assert(!removes);finish(1);return 0;}
 if(!strcmp(mode,"file-cap")||!strcmp(mode,"manifest-cap")||!strcmp(mode,"old-long")||!strcmp(mode,"old-deep")){assert(!pinsys_auto_stage_open("test.auto",1));finish(1);return 0;}
 if(!strcmp(mode,"dirty")||!strcmp(mode,"extra")||!strcmp(mode,"duplicate")){
  struct pinsys_auto_stage*j=pinsys_auto_stage_open("test.auto",1);
  if(!strcmp(mode,"duplicate")){assert(!j);finish(1);return 0;}
  assert(j);trust(j);int r=0;for(int i=0;i<10000&&!r;i++)r=pinsys_auto_stage_step(j);assert(r==PINSYS_E_VERIFY);pinsys_auto_stage_close(j);finish(1);return 0;
 }
 if(!strcmp(mode,"wrong-origin")){
  struct pinsys_auto_stage *j=pinsys_auto_stage_open("test.auto",1);assert(j);size_t n;char *raw=pinsys_read_file(PIN_ROOT_CARD,"pinstant/cache/origin.json",&n);assert(raw);assert(pinsys_auto_stage_trust(j,raw)==PINSYS_E_VERIFY);free(raw);pinsys_auto_stage_close(j);finish(1);return 0;
 }
 struct pinsys_auto_stage*j=base();assert(!pinsys_auto_stage_package(j,"pinstant/cache/package.zst",2));
 // Recovery and a second prepare cannot collect/overwrite this live transaction.
 assert(pinsys_auto_recover_step()==PIN_E_BUSY);
 struct pinsys_auto_stage *other=base();assert(pinsys_auto_stage_package(other,"pinstant/cache/package.zst",2)==PIN_E_BUSY);pinsys_auto_stage_close(other);
 if(!strcmp(mode,"cancel")){for(int i=0;i<4;i++)assert(!pinsys_auto_stage_step(j));pinsys_auto_stage_close(j);recover();finish(1);return 0;}
 int r=0;for(int i=0;i<20000&&!r;i++){
  if(!injected&&j->phase==AU_ELF&&(!strcmp(mode,"persisted-bad")||!strcmp(mode,"persisted-manifest"))){char path[256];snprintf(path,sizeof path,"%s/%s",j->stage,!strcmp(mode,"persisted-bad")?"data.bin":"manifest.json");contents(path,"BAD");injected++;}
  r=pinsys_auto_stage_step(j);
 }
 int reject=!strcmp(mode,"legacy-native-future-table")||!strcmp(mode,"legacy-explicit-min")||!strcmp(mode,"legacy-future-version")||!strcmp(mode,"legacy-future-abi")||!strcmp(mode,"legacy-malformed-type")||!strcmp(mode,"app-background-old")||!strcmp(mode,"app-background-new")||!strcmp(mode,"app-background-malformed")||!strcmp(mode,"app-saver")||!strcmp(mode,"app-saver-alias")||!strcmp(mode,"app-saver-mixed")||!strcmp(mode,"app-saver-new")||!strcmp(mode,"app-unknown")||!strcmp(mode,"new-long")||!strcmp(mode,"new-deep")||!strcmp(mode,"wrapped-version")||!strcmp(mode,"new-duplicate")||!strcmp(mode,"persisted-bad")||!strcmp(mode,"persisted-manifest")||!strcmp(mode,"bad-package")||!strcmp(mode,"permissions")||!strcmp(mode,"future")||!strcmp(mode,"wrong-id")||!strcmp(mode,"truncated")||!strcmp(mode,"data-sync")||!strcmp(mode,"data-close")||!strcmp(mode,"manifest-sync")||!strcmp(mode,"manifest-close");
 if(reject){assert(r<0);if(strstr(mode,"-sync")||strstr(mode,"-close"))assert(injected);pinsys_auto_stage_close(j);recover();finish(1);return 0;}
 assert(r==2);assert(pinsys_installed_version("test.auto")==1);
 if(!strcmp(mode,"changed-base-manifest")){
  size_t n;char *raw=pinsys_read_file(PIN_ROOT_CARD,"pinstant/games/test.auto/manifest.json",&n);assert(raw);raw=realloc(raw,n+2);assert(raw);raw[n]=' ';raw[n+1]=0;contents("pinstant/games/test.auto/manifest.json",raw);free(raw);
  assert(pinsys_auto_stage_commit(j)==PIN_E_BUSY);pinsys_auto_stage_close(j);recover();finish(1);return 0;
 }
 char old[120],stage[120];snprintf(old,sizeof old,"%s",j->old);snprintf(stage,sizeof stage,"%s",j->stage);
 int gap=!strcmp(mode,"crash-gap")||!strcmp(mode,"bad-old")||!strcmp(mode,"restore-fail");
 if(!strcmp(mode,"rollback")||gap){fail_rename=2;fail_rollback=gap;}
 int installed=pinsys_auto_stage_commit(j);pinsys_auto_stage_close(j);
 if(fail_rename){
  assert(installed<0);fail_rename=fail_rollback=0;
  if(!strcmp(mode,"bad-old")){
   char manifest[256];snprintf(manifest,sizeof manifest,"%s/manifest.json",old);contents(manifest,"{bad}");assert(recover_error()==PINSYS_E_VERIFY);
   struct pin_stat st;assert(!h_stat(PIN_ROOT_CARD,AUTO_JOURNAL,&st));
   // Unresolved transaction remains authoritative: a new prepare cannot replace it.
   struct pinsys_auto_stage blocked={.phase=AU_CLEAN,.from=1};assert(pinsys_auto_stage_package(&blocked,"pinstant/cache/package.zst",2)==PINSYS_E_VERIFY);
   copy_file("pinstant/cache/origin.json",manifest);pinsys_auto_recover_retry();
  }
  if(!strcmp(mode,"restore-fail")){fail_rename=renames+1;assert(recover_error()==PIN_E_IO);fail_rename=0;pinsys_auto_recover_retry();}
  recover();finish(1);return 0;
 }
 assert(!installed&&pinsys_installed_version("test.auto")==2);
 if(!strcmp(mode,"corrupt-new"))contents("pinstant/games/test.auto/data.bin","BAD");
 if(!strcmp(mode,"missing-new"))assert(!h_remove(PIN_ROOT_CARD,"pinstant/games/test.auto/data.bin"));
 if(!strcmp(mode,"corrupt-manifest"))contents("pinstant/games/test.auto/manifest.json","{bad}");
 if(!strcmp(mode,"recover-stat-io")){stat_io=1;assert(recover_error()==PIN_E_IO);stat_io=0;pinsys_auto_recover_retry();}
 recover();
 int rolled=!strcmp(mode,"corrupt-new")||!strcmp(mode,"missing-new")||!strcmp(mode,"corrupt-manifest");
 finish(rolled?1:2);return 0;
}
