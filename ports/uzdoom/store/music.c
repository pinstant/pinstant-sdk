// SPDX-License-Identifier: GPL-3.0-or-later
// Feed the cart's GENMIDI instruments and UZDoom's resolved song to Pinstant OPL.
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "i_sound.h"
#include "opl/pin_opl.h"
#include <pinstant/pin.h>
extern const music_module_t music_opl_module;
int snd_samplerate=44100;
static unsigned char instruments[8+175*68];
static int ready, bank;
static void *song;
int W_CheckNumForName(const char *n){return bank && strcmp(n,"GENMIDI")==0?0:-1;}
int W_LumpLength(int i){return i==0 ? sizeof instruments : 0;}
void *W_CacheLumpNum(int i,int tag){return i==0?instruments:NULL;}
void W_ReleaseLumpNum(int i){}
void W_ReleaseLumpName(const char *n){}
const char *DEH_String(const char *s){return s;}
void *Z_Malloc(int n,int tag,void *user){
 void *p=malloc(n); if(user)*(void**)user=p;return p;
}
void Z_Free(void *p){free(p);}
int M_snprintf(char *b,size_t n,const char *fmt,...){
 va_list ap;va_start(ap,fmt);int r=vsnprintf(b,n,fmt,ap);va_end(ap);return r;
}
boolean M_StringConcat(char *b,const char *s,size_t n){
 size_t x=strlen(b);return x<n && (size_t)snprintf(b+x,n-x,"%s",s)<n-x;
}
void uz_music_bank(const void *data,size_t n){
 if(n<sizeof instruments || ready)return;
 memcpy(instruments,data,sizeof instruments);
 bank=1;
 ready=music_opl_module.Init();
 pin_log("UZ GENMIDI init %d",ready);
}
void uz_music_stop(void){
 if(!ready||!song)return;
 music_opl_module.StopSong();
 music_opl_module.UnRegisterSong(song);
 song=NULL;
}
void uz_music_volume(float v){
 if(ready) music_opl_module.SetMusicVolume(v<=0?0:v>=1?127:(int)(127*v));
}
int uz_music_play(void *p,size_t len,int loop,float volume){
 if(!ready || !p || !len || len>16*1024*1024)return 0;
 uz_music_stop();
 song=music_opl_module.RegisterSong(p,(int)len);
 if(!song)return 0;
 uz_music_volume(volume);
 music_opl_module.PlaySong(song,loop!=0);
 pin_log("UZ OPL playing %u bytes",(unsigned)len);
 return 1;
}
void uz_music_poll(void){if(song)I_PinMusicPoll();}
void uz_music_pause(int pause){
 if(song){ if(pause) music_opl_module.PauseMusic(); else music_opl_module.ResumeMusic(); }
}
