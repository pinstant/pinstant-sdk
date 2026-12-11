/* Production port output against fragmented, stalled and failing writes. MIT. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stream_output.h"
#include "../quake/src/snd_pin.c"
const struct pin_abi *__pin_abi;
volatile dma_t *shm;
int paintedtime;
static int mode, calls, destroyed;
static int16_t received[100000];
static unsigned samples;
void Con_Printf(char *fmt,...) { (void)fmt; }
pin_voice_t pin_stream_create(const struct pin_audio_fmt *f,uint32_t ms,uint32_t low,uint32_t flags)
{ (void)ms;(void)low;assert(f->channels==2 && f->format==PIN_AUDIO_S16 && (flags&PIN_STREAM_RESUME));return 7; }
int pin_voice_destroy(pin_voice_t v) {assert(v==7);destroyed++;return 0;}
static int64_t write_pcm(pin_voice_t v,const void *p,uint32_t n) {
 assert(v==7 && !(n%4));calls++;
 if(mode==2) return n+4;
 if(mode==3) return -5;
 if(mode==1 && calls%5==0) return PIN_E_AGAIN;
 if(mode==1 && calls%7==0) return 0;
 unsigned count=n/2;if(mode==1 && count>14)count=14;
 memcpy(received+samples,p,count*2);samples+=count;return count*2;
}
static int64_t queued(pin_voice_t v) {(void)v;return 0;}
int main(void) {
 struct pin_abi a={.size=sizeof a,.audio_stream_write=write_pcm,.audio_stream_queued=queued};__pin_abi=&a;
 struct port_stream s={.voice=PIN_E_NOSYS};assert(port_stream_open(&s,48000));
 int16_t pcm[20000];for(unsigned i=0;i<20000;i++)pcm[i]=(int16_t)(i*37);
 mode=1;unsigned at=0;
 while(at<10000 || s.frames) {
  unsigned n=at<10000 ? 10000-at : 0;if(n>37)n=37;
  unsigned took=port_stream_append(&s,pcm+at*2,n);at+=took;
  assert(port_stream_flush(&s));assert(port_stream_queued(&s)==(int)s.frames);
 }
 assert(samples==20000 && !memcmp(received,pcm,sizeof pcm));
 port_stream_close(&s);assert(destroyed==1);
 samples=calls=0;assert(SNDDMA_Init());
 for(unsigned i=0;i<6000;i++)ring[i]=(short)(i*13);
 paintedtime=3000;
 for(unsigned i=0;submitted<3000 && i<10000;i++)SNDDMA_Submit();
 assert(submitted==3000 && samples==6000 && !memcmp(received,ring,12000));
 assert(SNDDMA_GetDMAPos()==6000);
 /* Exercise Quake's circular source across a ring boundary. */
 submitted=paintedtime=8000;samples=calls=0;
 int16_t expected[800];for(unsigned i=0;i<400;i++)for(int c=0;c<2;c++) {
  short v=(short)(i*7+c);ring[((8000+i)&8191)*2+c]=v;expected[i*2+c]=v;
 }
 paintedtime=8400;for(unsigned i=0;submitted<8400 && i<10000;i++)SNDDMA_Submit();
 assert(samples==800 && !memcmp(received,expected,sizeof expected));
 mode=2;paintedtime=8401;SNDDMA_Submit();assert(!open_ok && destroyed==2);
 assert(port_stream_open(&s,48000));port_stream_append(&s,pcm,2);mode=3;
 assert(!port_stream_flush(&s) && s.voice<0 && destroyed==3);
 puts("port streams: exact PCM through partial/zero/AGAIN, Quake wrap/position and protocol/error cleanup passed");
}
