/* SPDX-License-Identifier: MIT
 * Embedded full-resolution SDK services. One game and PCM stream per launch.
 * This adapter lives in the native slice so the SDK's pointer widths match. */
#define PIN_SDK_INTERNAL 1
#include <pinstant/pin.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <string.h>
#include "full.h"
static const struct full_host *h;
static unsigned *buffers[3];
static unsigned held,last,quit;
static uint64_t elapsed;
clock_t clock(void){return (clock_t)pin_time_us();}
void __pin_heap_init(void){libc_heap_init(h->heap,h->capacity);}
void pin_log(const char *format,...){(void)format;}
void pin_yield(void){}
int pin_loading(uint32_t ms){return 0;}
void pin_cache_clean(const void *p,size_t n){}
uint64_t pin_time_us(void){
    unsigned t=h->time();
    elapsed+=(unsigned)(t-last);
    last=t;
    return elapsed;
}
static int create(uint64_t size,uint32_t flags,struct pin_bo *out){
    unsigned i=buffers[1]?2:1;
    if(buffers[i]||size>(16u<<20)||!(buffers[i]=calloc(1,size)))return -1;
    *out=(struct pin_bo){.size=size,.handle=i,.map=buffers[i]};
    return 0;
}
static int release(uint32_t i){
    if(!i||i>2)return -1;
    free(buffers[i]);buffers[i]=NULL;return 0;
}
static int display(const struct pin_plane *p,uint32_t n,uint32_t flags){
    if(n!=1||p->bo_handle>2||!buffers[p->bo_handle])return -1;
    h->show(buffers[p->bo_handle],p->src_w,p->src_h,p->pitch/4);
    return 0;
}
int pin_request_quit(void){quit=1;return 0;}
static int events(struct pin_event *e,uint32_t n){
    static const int map[]={PIN_PAD_UP,PIN_PAD_DOWN,PIN_PAD_LEFT,PIN_PAD_RIGHT,
        PIN_PAD_A,PIN_PAD_B,PIN_PAD_X,PIN_PAD_START,PIN_PAD_LB,PIN_PAD_RB,PIN_PAD_Y};
    unsigned k=h->input(),used=0;
    if((quit||(k&0x300)==0x300)&&n){
        *e=(struct pin_event){.type=PIN_EV_QUIT_REQUEST};return 1;
    }
    for(unsigned i=0;i<sizeof map/sizeof *map && used<n;i++)
        if((held^k)&(1u<<i)){
            held^=1u<<i;
            e[used++]=(struct pin_event){.type=PIN_EV_PAD_BUTTON,.device=1,.code=map[i],.value=(k>>i)&1};
        }
    return used;
}
void *pin_game_load(const char *name,size_t *len){
    for(unsigned i=0;i<h->count;i++){
        const struct full_file *f=h->files+i;
        if(strcmp(f->name,name))continue;
        char *p=malloc(f->size+1);
        if(!p)return NULL;
        memcpy(p,h->data+f->pos,f->size);p[f->size]=0;
        if(len)*len=f->size;
        return p;
    }
    return NULL;
}
int pin_save_write(const char *name,const void *p,size_t n){return h->write(name,p,n);}
int64_t pin_save_read(const char *name,void *p,size_t n){return h->read(name,p,n);}
void *pin_save_load(const char *name,size_t *len){
    char *p=malloc(262145);
    if(!p)return NULL;
    int n=h->read(name,p,262144);
    if(n<0||n>262144){free(p);return NULL;}
    p[n]=0;if(len)*len=n;return p;
}
static int unavailable(uint32_t root,const char *name,uint32_t flags){return PIN_E_NOENT;}
static uint64_t end_us;
static int audio_open(struct pin_audio_config *c){
    end_us=0;
    return h->open&&c->rate==48000&&c->channels==2&&c->format==PIN_AUDIO_S16&&
        h->open(48000,2)==48000?0:PIN_E_NOSYS;
}
static int audio_close(void){return h->close?h->close():0;}
static int queued(void){
    uint64_t now=pin_time_us();
    return now<end_us?(int)((end_us-now)*48/1000):0;
}
static int pcm(const void *p,uint32_t n){
    if(!h->pcm)return PIN_E_NOSYS;
    int rc=h->pcm(p,n);
    if(rc>0){
        uint64_t now=pin_time_us();
        if(end_us<now)end_us=now;
        end_us+=rc*1000u/48;
    }
    return rc;
}
static pin_voice_t stream(const struct pin_stream_cfg *c){
    struct pin_audio_config cfg={c->fmt.rate,c->fmt.channels,c->fmt.format,4096};
    return audio_open(&cfg)<0?PIN_E_NOSYS:1;
}
static int64_t stream_write(pin_voice_t v,const void *p,uint32_t n){
    int rc=pcm(p,n/4);
    return rc<0?rc:rc?rc*4:PIN_E_AGAIN;
}
static int64_t stream_queued(pin_voice_t v){return queued()*4;}
static int destroy(pin_voice_t v){return audio_close();}
static int finish(pin_voice_t v){return 0;}
static int state(pin_voice_t v,struct pin_voice_state *s){
    *s=(struct pin_voice_state){.state=queued()?PIN_VSTATE_PLAYING:PIN_VSTATE_DRAINED};
    return 0;
}
static const struct pin_abi abi={
    .size=sizeof abi,.abi_major=PIN_ABI_MAJOR,.gpu_bo_create=create,.gpu_bo_free=release,
    .display_commit=display,.event_poll=events,.fs_open=unavailable,
    .audio_open=audio_open,.audio_close=audio_close,.audio_write=pcm,.audio_queued=queued,
    .audio_stream_create=stream,.audio_stream_write=stream_write,.audio_stream_queued=stream_queued,
    .audio_voice_destroy=destroy,.audio_stream_end=finish,.audio_voice_state=state
};
const struct pin_abi *__pin_abi=&abi;
int full_main(const struct full_host *host){
    h=host;
    __pin_heap_init();
    last=h->time();
    for(unsigned i=0;i<h->count;i++){
        const struct full_file *f=h->files+i;
        if(ramfs_add(f->name,(void *)(h->data+f->pos),f->size)<0)return -1;
    }
    return pin_main(0,NULL);
}
