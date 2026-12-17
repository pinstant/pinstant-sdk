/* SPDX-License-Identifier: MIT
 * Engine 2.0 stereo mixer. One instance per cart, driven by its main loop.
 * PCM sources are borrowed until their voice ends or is replaced. */
#pragma once
#include "dual.h"
#define CART_AUDIO_RATE 48000u
#define CART_AUDIO_VOICES 8u
struct cart_voice {
    const int16_t *samples;
    uint32_t frames,position;
    uint16_t left,right;
    int loop;
};
struct cart_mixer {
    const struct cart_engine2 *host;
    struct cart_voice voice[CART_AUDIO_VOICES];
    uint32_t last,fraction,due,start,end;
    int16_t pcm[256*2];
};
static inline int cart_has_audio(const struct cart_api *api){
    const struct cart_engine2 *h=cart_engine(api);
    return h&&(api->features&CART_AUDIO)&&h->audio_open&&h->audio_write&&
           h->audio_close&&h->clock_us;
}
static inline void cart_audio_close(struct cart_mixer *m){
    if(m->host)m->host->audio_close();
    m->host=NULL;
}
/* Call once on fresh storage. Close before re-opening. */
static inline int cart_audio_open(struct cart_mixer *m,const struct cart_api *api){
    m->host=NULL;
    if(!cart_has_audio(api))return -1;
    const struct cart_engine2 *h=cart_engine(api);
    int rate=h->audio_open(CART_AUDIO_RATE,2);
    if(rate<0)return rate;
    if(rate!=(int)CART_AUDIO_RATE){h->audio_close();return -1;}
    for(unsigned i=0;i<CART_AUDIO_VOICES;i++)m->voice[i].frames=0;
    m->host=h;m->last=h->clock_us();
    m->fraction=m->start=m->end=0;
    m->due=2048;
    return 0;
}
/* Mono signed 16-bit PCM at 48 kHz. Gain per channel 0..256 (unity). */
static inline int cart_audio_play(struct cart_mixer *m,unsigned slot,const int16_t *pcm,
                                  uint32_t frames,unsigned left,unsigned right,int loop){
    if(!m->host||slot>=CART_AUDIO_VOICES||!pcm||!frames||left>256||right>256)return -1;
    struct cart_voice *v=&m->voice[slot];
    v->samples=pcm;v->frames=frames;v->position=0;
    v->left=left;v->right=right;v->loop=loop;
    return 0;
}
static inline void cart_audio_stop(struct cart_mixer *m,unsigned slot){
    if(slot<CART_AUDIO_VOICES)m->voice[slot].frames=0;
}
static inline int16_t cart_audio_clip(int x){
    x/=256;
    return x>32767?32767:x< -32768?-32768:x;
}
static inline void cart_audio_mix(struct cart_mixer *m,unsigned count){
    if(count>256)count=256;
    for(unsigned f=0;f<count;f++){
        int l=0,r=0;
        for(unsigned i=0;i<CART_AUDIO_VOICES;i++){
            struct cart_voice *v=&m->voice[i];
            if(!v->frames)continue;
            int s=v->samples[v->position++];
            l+=s*v->left;r+=s*v->right;
            if(v->position==v->frames){
                if(v->loop)v->position=0;
                else v->frames=0;
            }
        }
        m->pcm[2*f]=cart_audio_clip(l);m->pcm[2*f+1]=cart_audio_clip(r);
    }
    m->start=0;m->end=count;
}
/* Call before present. Retain any unaccepted tail. Bound catch-up after
 * suspend and cap the number of backend calls even for one-frame writes. */
static inline int cart_audio_pump(struct cart_mixer *m){
    if(!m->host)return 0;
    uint32_t now=m->host->clock_us(),us=now-m->last;
    m->last=now;
    unsigned ticks=(us>85000?85000:us)*48+m->fraction;
    m->fraction=ticks%1000;
    m->due+=ticks/1000;
    if(m->due>4096)m->due=4096;
    int total=0;
    for(int calls=0;calls<16&&m->due;calls++){
        if(m->start==m->end)cart_audio_mix(m,m->due>256?256:m->due);
        unsigned n=m->end-m->start;
        int accepted=m->host->audio_write(m->pcm+2*m->start,n);
        if(accepted<0||(unsigned)accepted>n){cart_audio_close(m);return -1;}
        if(!accepted)break;
        m->start+=accepted;m->due-=accepted;total+=accepted;
    }
    return total;
}
