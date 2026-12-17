/* SPDX-License-Identifier: MIT */
#include "cart_audio.h"
#include <assert.h>
#include <stdio.h>
static unsigned now,closed,limit,total;
static int rate=48000;
static int16_t result[16384];
static uint32_t CART_CALL clock_us(void){return now;}
static int CART_CALL open_stream(uint32_t hz,uint32_t channels){
    assert(hz==48000&&channels==2);return rate;
}
static int CART_CALL close_stream(void){closed++;return 0;}
static int CART_CALL push(const void *data,uint32_t n){
    const int16_t *s=data;
    if(limit==999)return -1;
    if(n>limit)n=limit;
    assert(total+n<=8192);
    for(unsigned i=0;i<2*n;i++)result[2*total+i]=s[i];
    total+=n;
    return n;
}
int main(void){
    struct cart_engine2 e={0};
    struct cart_api *a=&e.pgl.surface.base.v1;
    a->size=sizeof e;a->major=1;a->level=5;a->features=CART_CORE2;
    struct cart_mixer m;
    e.clock_us=clock_us;e.audio_open=open_stream;e.audio_close=close_stream;
    assert(cart_audio_open(&m,a)<0&&!cart_audio_pump(&m));
    a->features|=CART_AUDIO;
    assert(!cart_has_audio(a));
    e.audio_write=push;
    rate=-1;assert(cart_audio_open(&m,a)<0&&!closed);
    rate=44100;assert(cart_audio_open(&m,a)<0&&closed==1);
    rate=48000;now=UINT32_MAX-499;
    assert(!cart_audio_open(&m,a));
    int16_t wave[]={30000,-30000,1000};
    assert(cart_audio_play(&m,8,wave,3,256,256,0)<0);
    assert(cart_audio_play(&m,0,wave,3,257,256,0)<0);
    assert(!cart_audio_play(&m,0,wave,3,256,128,1));
    assert(!cart_audio_play(&m,1,wave,2,256,0,0));
    assert(!cart_audio_pump(&m));
    limit=1;assert(cart_audio_pump(&m)==16);
    now=500;limit=256;
    assert(cart_audio_pump(&m)==2048+48-16);
    assert(result[0]==32767&&result[2]==-32768);
    for(unsigned i=0;i<total;i++){
        assert(result[2*i+1]==wave[i%3]/2);
        if(i>=2)assert(result[2*i]==wave[i%3]);
    }
    cart_audio_stop(&m,0);
    for(int i=0;i<1000;i++){now++;cart_audio_pump(&m);}
    assert(total==2048+96&&result[2*total-1]==0);
    now+=10000000;assert(cart_audio_pump(&m)<=4096);
    now+=1000;limit=999;
    assert(cart_audio_pump(&m)<0&&closed==2&&!cart_audio_pump(&m));
    cart_audio_close(&m);assert(closed==2);
    puts("PASS mixer, clipping, loop, pan, clock wrap, backpressure, errors and fallback");
}
