#!/usr/bin/env python3
"""Exercise production adoption orchestration with deterministic store/FS faults."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[3]
def function(source,name):
 start=source.index('static int '+name+'(');at=source.index('{',start);depth=1;end=at+1
 while depth:
  if source[end]=='{':depth+=1
  elif source[end]=='}':depth-=1
  end+=1
 return source[start:end]
def main():
 source=(ROOT/'runtime/libpinshell/shell_store.c').read_text()
 code=r'''
#include <assert.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_shell.h>
#include <pinstant/pinsys.h>
#include "pinsys_int.h"
typedef struct {int store,expected_from,expected_to,phase,state; char id[65],store_id[40],store_base[128];uint64_t total,bytes;volatile int inst;} dl_t;
typedef struct {struct {char type[16];}g;} game_t;
static struct pin_abi abi;const struct pin_abi *__pin_abi=&abi;
static int fault,downloaded,installed,linked,safe_calls;static char reply[2048],last_error[256];
void psa_log(const char*f,...){(void)f;}
int pinsys_fail(int e,const char*f,...){va_list args;va_start(args,f);vsnprintf(last_error,sizeof last_error,f,args);va_end(args);return e;}
int pinsys_store_get(int i,struct pinsys_store*s){assert(i==0);memset(s,0,sizeof *s);strcpy(s->id,"selected-store");strcpy(s->url,"https://selected.example");s->enabled=1;return 0;}
int pinsys_installed_version(const char*id){assert(!strcmp(id,"test.auto"));return 1;}
int pinsys_game_origin(const char*id){(void)id;return PINSYS_ORIGIN_SIDELOADED;}
int psa_app_suspended(char id[65]){(void)id;return fault==5?1:0;}
static int suspension(struct pin_suspend_entry*list,uint32_t cap,uint32_t off){assert(cap==49&&!off);if(fault==16)return 49;if(fault==6||fault>=9){memset(list,0,sizeof *list);list->valid=fault<13||fault==17;list->in_ram=fault>=17;strcpy(list->id,fault==6||fault==13?"test.auto":"resume.app");return 1;}return 0;}
static game_t*game_find(int store,const char*id){(void)store;(void)id;static game_t g;strcpy(g.g.type,fault>=9?"engine":"game");return &g;}
int pinsys_api(const char*m,const char*p,const char*j,int auth,char**out,size_t*n){assert(!strcmp(m,"GET")&&!strcmp(p,"/api/v1/games/test.auto")&&!j&&!auth);*out=strdup(reply);*n=strlen(reply);return 200;}
int pinsys_needs_console_update(const char*j,const json_tok_t*t,int n,int o){(void)j;(void)t;(void)n;(void)o;return 0;}
int pinsys_download(const char*u,const char*d,uint64_t size,const char*sha,volatile uint64_t*b){assert(!strcmp(u,"https://selected.example/full"));assert(strstr(d,"adopt-test.auto-2.tar.zst"));assert(size==123&&strlen(sha)==64);downloaded++;*b=size;return fault==1?PIN_E_IO:0;}
int pinsys_install_sideload_update(const char*p,const char*id,int from,int to,volatile int*progress){assert(strstr(p,"adopt-test.auto-2.tar.zst")&&!strcmp(id,"test.auto")&&from==1&&to==2&&progress);installed++;return fault==2?PIN_E_IO:0;}
int pinsys_card_rmtree(const char*p){assert(strstr(p,"adopt-test.auto-2.tar.zst"));return 0;}
int pinsys_game_set_origin(const char*id,int store){assert(!strcmp(id,"test.auto")&&store==0&&installed);linked++;return fault==3?PIN_E_IO:0;}
'''
 code+=r'''
static int id_ok(const char*id){return id&&id[0]&&!strstr(id,"/");}
int pinsys_path_ok(const char*p){return p&&p[0]&&!strstr(p,"..");}
static int manifest_stat(uint32_t r,const char*p,struct pin_stat*s){(void)r;(void)p;*s=(struct pin_stat){.type=PIN_FT_FILE,.size=512};return 0;}
void*pinsys_read_file(uint32_t r,const char*p,size_t*n){assert(fault<13);(void)r;const char*j;
if(strstr(p,"resume.app"))j=fault==9?"{\"id\":\"resume.app\",\"type\":\"game\",\"entry\":\"game.elf\"}":fault==12||fault==15?"{bad}":fault==11?"{\"id\":\"resume.app\",\"requires\":{\"format\":\"snes\"}}":"{\"id\":\"resume.app\",\"requires\":{\"format\":\"nes\"}}";
else j="{\"id\":\"test.auto\",\"type\":\"engine\",\"provides\":[{\"format\":\"nes\"}]}";
*n=strlen(j);return strdup(j);}
'''
 code+=function(source,'adopt_safe')+'\n'+function(source,'adopt_full')
 code+=r'''
int main(void){abi.size=sizeof abi;abi.app_suspend_list=suspension;abi.fs_stat=manifest_stat;
const char*base="{\"id\":\"test.auto\",\"latest_version\":2,\"origin\":{\"store_id\":\"selected-store\"},\"full\":{\"version\":2,\"size\":123,\"url\":\"https://selected.example/full\",\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}}";
for(fault=0;fault<=18;fault++){strcpy(reply,base);downloaded=installed=linked=safe_calls=0;
if(fault==4){char*p=strstr(reply,"selected-store");p[0]='x';}
if(fault==7){char*p=strstr(reply,"latest_version\":2");p[strlen("latest_version\":")]='3';}
if(fault==8){char*p=strstr(reply,"aaaaaaaa");p[0]='z';}
dl_t d={.store=0,.expected_from=1,.expected_to=2};strcpy(d.id,"test.auto");strcpy(d.store_id,"selected-store");strcpy(d.store_base,"https://selected.example");
int r=adopt_full(&d);assert((!fault||fault==6||(fault>=9&&fault<=15))?r==0:r<0);
if(!fault||fault==6||(fault>=9&&fault<=15)){assert(downloaded==1&&installed==1&&linked==1);}else if(fault==1){assert(downloaded==1&&!installed&&!linked);}else if(fault==2){assert(installed==1&&!linked);}else if(fault==3){assert(installed==1&&linked==1&&r==PINSYS_E_STORE);}else assert(!downloaded&&!installed&&!linked);
if(fault==16)assert(strstr(last_error,"too large"));if(fault>=17)assert(strstr(last_error,"paused in memory"));
printf("adoption orchestration fault %d PASS\n",fault);}
return 0;}
'''
 with tempfile.TemporaryDirectory(prefix='pinshell-adopt-') as td:
  p=Path(td);(p/'test.c').write_text(code)
  subprocess.run(['gcc','-D_GNU_SOURCE','-O1','-g','-fsanitize=address,undefined','-fno-pie','-no-pie','-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/libpinsys'),str(p/'test.c'),str(ROOT/'runtime/libpinsys/json.c'),'-o',str(p/'test')],check=True)
  subprocess.run([str(p/'test')],check=True)
if __name__=='__main__':main()
