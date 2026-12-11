#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline fault injection against the actual local-art and card-event functions."""
from pathlib import Path
import subprocess, sys
sdk=Path(__file__).resolve().parents[2]
s=(sdk/'runtime/libpinshell/shell_core.c').read_text()
def section(a,b):return s[s.index(a):s.index(b,s.index(a))]
functions=section('static uint32_t art_retry_epoch', '\nstatic void busy_cb')
functions+=section('static void card_refresh(void)\n{','\nvoid ps_card_touch')
functions+=section('static uint32_t *local_art_read','\n// ------------------------------------------------------------------ launch')
functions+=section('struct pin_image pin_shell_system_art(', '\nint pin_shell_app_tags')
prefix=r"""
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#define PIN_ART_KINDS 5
#define PINSYS_SYS_ART 4
#define PSA_ROOT_CARD 0
#define PSA_ROOT_APPS 1
#define PIN_CARD_READY 1
#define PIN_CARD_BUSY 2
#define PSA_EV_CARD 1
#define PSA_EV_JOB 2
#define GAMES_DIR "pinstant/games"
struct pin_image {uint32_t *pixels;int w,h;};
typedef struct {struct {char id[65];} info;char media[5][128];uint32_t *art[5];int art_w[5],art_h[5];uint64_t art_retry_at[5];uint32_t art_retry_gen[5];} app_t;
typedef struct {struct {struct {char media[4][160];} system;char format[33];} f;uint32_t *art[4];int art_w[4],art_h[4];uint64_t art_retry_at[4];uint32_t art_retry_gen[4];} sys_t;
static app_t apps[1];static sys_t syss[1];static int n_apps=1,n_syss=1;
typedef struct {uint32_t generation;int state,progress;} psa_card_t;
static psa_card_t kc,test_card;static int kc_ok,apps_dirty;static uint32_t card_gen;static uint64_t inbox_t;
static int reads,decodes,logs,read_mode,decode_fail,card_error,checks;static uint64_t now,read_cost;
static char last_log[512];
static void ps_init(void){}static void systems_ensure(void){}static void inbox_count(void){}
static int psa_card_info(psa_card_t*c){*c=test_card;return card_error;}
static uint64_t psa_now_ms(void){return now;}
static void psa_log(const char *fmt,...){va_list ap;va_start(ap,fmt);vsnprintf(last_log,sizeof last_log,fmt,ap);va_end(ap);logs++;}
static void *psa_read(int root,const char *path,size_t *len){(void)path;reads++;now+=read_cost;if(read_mode==1||(read_mode==2&&root==PSA_ROOT_CARD))return 0;*len=1;return malloc(1);}
static uint32_t *ps_decode_image(const void *raw,size_t n,int*w,int*h){(void)raw;(void)n;decodes++;if(decode_fail){decode_fail--;return 0;}*w=3;*h=2;return calloc(6,4);}
static void check(int ok,const char*label){checks++;if(!ok){fprintf(stderr,"FAILED: %s\n",label);exit(1);}}
"""
tests=r"""
static void reset(void){for(int k=0;k<5;k++)free(apps[0].art[k]);for(int k=0;k<4;k++)free(syss[0].art[k]);memset(apps,0,sizeof apps);memset(syss,0,sizeof syss);strcpy(apps[0].info.id,"org.test.app");strcpy(apps[0].media[2],"media/logo.png");strcpy(syss[0].f.format,"gba");strcpy(syss[0].f.system.media[2],"pinstant/games/org.test.engine/media/logo.png");reads=decodes=logs=read_mode=decode_fail=card_error=0;now=read_cost=0;art_retry_epoch=1;kc_ok=0;kc.state=test_card.state=PIN_CARD_READY;kc.generation=test_card.generation=1;last_log[0]=0;}
int main(void){
 reset();read_mode=1;check(!pin_shell_system_art(0,2).pixels,"initial system read fails");check(reads==1&&logs==1,"one attempt and diagnostic");check(strstr(last_log,"system gba kind 2 read failed")&&strstr(last_log,"media/logo.png"),"system log has kind/path/reason");
 read_mode=0;now=4999;check(!pin_shell_system_art(0,2).pixels&&reads==1,"no retry before deadline");now=5000;struct pin_image im=pin_shell_system_art(0,2);check(im.pixels&&im.w==3&&im.h==2&&reads==2,"retry recovers system wordmark");check(pin_shell_system_art(0,2).pixels==im.pixels&&reads==2,"successful cache avoids I/O");art_retry_reset();check(pin_shell_system_art(0,2).pixels==im.pixels&&reads==2,"event reset preserves successful art");
 reset();decode_fail=1;check(!pin_shell_system_art(0,2).pixels&&decodes==1,"decode failure");check(strstr(last_log,"decode failed")!=0,"decode diagnostic");on_event(PSA_EV_JOB,0);check(pin_shell_system_art(0,2).pixels&&decodes==2,"completed job retries failed decode immediately");
 reset();read_mode=1;pin_shell_system_art(0,2);test_card.state=PIN_CARD_BUSY;on_event(PSA_EV_CARD,0);read_mode=0;check(!pin_shell_system_art(0,2).pixels&&reads==1,"busy event does not cause retry loop");test_card.state=PIN_CARD_READY;on_event(PSA_EV_CARD,0);check(pin_shell_system_art(0,2).pixels&&reads==2,"READY transition bypasses failure deadline");
 reset();read_mode=1;check(!pin_shell_app_art(0,2).pixels&&reads==2,"app tries card and apps roots");check(logs==1&&strstr(last_log,"app org.test.app"),"app diagnostic");read_mode=0;now=4999;check(!pin_shell_app_art(0,2).pixels&&reads==2,"app failure throttled");now=5000;im=pin_shell_app_art(0,2);check(im.pixels&&reads==3,"app retry recovers");check(pin_shell_app_art(0,2).pixels==im.pixels&&reads==3,"app cache hit");
 reset();read_mode=2;check(pin_shell_app_art(0,2).pixels&&reads==2&&logs==0,"apps-root fallback succeeds without warning");
 reset();decode_fail=1;check(!pin_shell_app_art(0,2).pixels,"app decode failure");on_event(PSA_EV_JOB,0);check(pin_shell_app_art(0,2).pixels!=0,"app decode recovers after job");
 reset();apps[0].media[2][0]=syss[0].f.system.media[2][0]=0;check(!pin_shell_app_art(0,2).pixels&&!pin_shell_system_art(0,2).pixels&&reads==0&&logs==0,"absent manifest path needs no I/O or warnings");check(!pin_shell_app_art(-1,2).pixels&&!pin_shell_app_art(0,5).pixels&&!pin_shell_system_art(1,2).pixels&&!pin_shell_system_art(0,4).pixels&&reads==0,"invalid indices rejected");
 reset();read_mode=1;pin_shell_system_art(0,2);now=5000;pin_shell_system_art(0,2);check(logs==2&&reads==2,"persistent failure logs once per retry window");pin_shell_system_art(0,2);check(logs==2&&reads==2,"persistent failure does not busy-loop");
 reset();read_mode=1;read_cost=100;pin_shell_app_art(0,2);check(now==200&&apps[0].art_retry_at[2]==5200,"deadline measured after slow I/O");read_mode=0;read_cost=0;now=5100;check(!pin_shell_app_art(0,2).pixels&&reads==2,"slow failure still receives full backoff");now=5200;check(pin_shell_app_art(0,2).pixels&&reads==3,"slow failure recovers");
 reset();read_mode=1;pin_shell_system_art(0,2);card_error=-1;on_event(PSA_EV_CARD,0);card_error=0;read_mode=0;on_event(PSA_EV_CARD,0);check(pin_shell_system_art(0,2).pixels!=0,"card-service recovery retries artwork");
 reset();printf("Local artwork recovery: %d checks passed\n",checks);return 0;
}
"""
out=sdk/'build/host-art-retry';out.mkdir(parents=True,exist_ok=True);c=out/'test.c';c.write_text(prefix+functions+tests);exe=out/('test.exe' if sys.platform=='win32' else 'test')
subprocess.run(['clang','-std=c11','-Wall','-Wextra','-D_CRT_SECURE_NO_WARNINGS',str(c),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)

