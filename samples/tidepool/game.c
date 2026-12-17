/* SPDX-License-Identifier: MIT
 * Tidepool, a one-button reef runner. */
#include "cart_audio.h"
#define LENGTH 6144
/* Triangle chirps with short attack and a tapered tail. */
static void effect(int16_t *dst,unsigned pitch,int slope){
    unsigned phase=0;
    for(int i=0;i<LENGTH;i++){
        phase+=pitch;pitch+=slope;
        int x=(phase>>16)&1023;
        int wave=(x<512?x:1023-x)-256;
        int envelope=i<96?i*64:LENGTH-i;
        dst[i]=(int16_t)(wave*envelope/256);
    }
}
static void cue(struct cart_mixer *mix,int16_t *sounds,unsigned id){
    if(sounds)cart_audio_play(mix,id,sounds+LENGTH*id,LENGTH,192,192,0);
}
typedef struct cart_level2 Game;

static void box(const Game *g,int x,int y,int w,int h,unsigned rgb){
    g->v1.rect(x,y,w,h,(rgb<<8)|255);
}
static void print(const Game *g,int x,int y,const char *s,int z,unsigned color){
    while(*s){
        const uint8_t *bits=g->assets+7*(*s++-32);
        for(int j=0;j<7;j++)for(int i=0;i<5;i++)
            if(bits[j]&(16>>i))box(g,x+i*z,y+j*z,z,z,color);
        x+=6*z;
    }
}
static void number(const Game *g,int x,unsigned score){
    char n[]={'0'+score/100%10,'0'+score/10%10,'0'+score%10,0};
    print(g,x,10,n,2,0xffecaa);
}
static void disk(const Game *g,int x,int y,int radius,unsigned color){
    for(int j=-radius;j<=radius;j++){
        int r=radius;
        while(r*r+j*j>radius*radius)--r;
        box(g,x-r,y+j,r*2+1,1,color);
    }
}
static void coast(const Game *g,unsigned t){
    for(int i=0;i<18;i++)box(g,0,i*8,320,8,0x151035+i*0x060306);
    for(int i=0;i<35;i++)box(g,i*113%320,i*23%87+22,1,1,0xffedc1);
    disk(g,243,83,28,0xffce9c);
    disk(g,232,75,21,0x462856);
    for(int i=0;i<84;i++){
        int h=3+(i*i*7%19);
        box(g,i*4-(int)(t/2%4),137-h,5,h,0x272351);
    }
    for(int i=0;i<13;i++)box(g,0,137+i*8,320,8,0x115579-i*0x000303);
    for(unsigned i=0;i<48;i++)
        box(g,(int)((i*79+640-t%320)%320),139+i*13%96,4+i%16,1,i%3?0x3385a3:0x78d7ce);
    box(g,0,188,320,3,0x78e5d5);
    for(int i=0;i<24;i++)box(g,16*i-(int)(t%16),191,8,2,0x319fb5);
}
static void rider(const Game *g,int h){
    box(g,47,183-h,30,4,0xff744e);
    box(g,73,181-h,7,3,0xffbe75);
    box(g,50,169-h,20,14,0xffdec0);
    box(g,55,161-h,15,12,0xffdec0);
    box(g,54,158-h,17,6,0xff704b);
    box(g,51,162-h,22,3,0xff9f52);
    box(g,65,167-h,3,4,0x281b38);
    box(g,49,174-h,23,6,0x49e9cc);
    box(g,37,173-h,14,3,0x49e9cc);
    box(g,40,176-h,9,2,0x1ebda9);
}
int32_t CART_CALL cart_main(const struct cart_api *a){
    const Game *g=(const Game*)a;
    if(a->size<sizeof *g||g->bytes!=448)return -1;
    struct cart_mixer mix;
    const struct cart_engine2 *host=cart_engine(a);
    int16_t *sounds=NULL;
    if(!cart_audio_open(&mix,a)){
        sounds=host->alloc(3*LENGTH*sizeof *sounds);
        if(!sounds)cart_audio_close(&mix);
        else{
            effect(sounds,330000,105);
            effect(sounds+LENGTH,1150000,150);
            effect(sounds+2*LENGTH,475000,-60);
            cart_audio_play(&mix,1,sounds+LENGTH,LENGTH,96,96,0);
        }
    }
    unsigned t=0,score=0,best=0,prior=0,round=0;
    int x=320,height=0,speed=0,state=0,taken=0;
    for(;;){
        unsigned k=a->buttons(),press=(k&~prior)&17;
        prior=k;
        if(k&32){cart_audio_close(&mix);if(sounds)host->release(sounds);return 0;}
        if(state!=1&&press){
            x=320;score=round=0;height=speed=taken=0;state=1;press=0;cue(&mix,sounds,0);
        }
        if(state==1){
            if(press&&!height){speed=13;cue(&mix,sounds,0);}
            height+=speed;
            if(height>0)--speed;else height=speed=0;
            int step=5+(round>5)+(round>12);
            x-=step;t+=step;
            if(x< -30){x=328+(round*53)%101;taken=0;round++;}
            if(x<75&&x>29&&height<22){state=2;cue(&mix,sounds,2);}
            if(x<72&&x>36&&height>=66&&!taken){taken=1;score+=3;cue(&mix,sounds,1);}
            if(state==1&&x<=28&&x+step>28)score++;
            if(score>best)best=score;
        }else t++;
        coast(g,t);
        for(int i=0;i<11;i++)box(g,x+10-i,164+i*2,1+2*i,24-i*2,0x322245);
        box(g,x+7,160,8,5,0xff6892);box(g,x+9,165,4,10,0xff6892);
        if(!taken){
            disk(g,x+11,97,7,0xffae43);disk(g,x+10,95,4,0xffeb91);
            box(g,x+9,92,2,5,0xfffee5);
        }
        rider(g,height);
        box(g,0,0,320,32,0x110e2d);
        print(g,10,10,"SURF",2,0x6bead9);number(g,70,score);
        print(g,208,10,"BEST",2,0x92adff);number(g,270,best);
        if(state!=1){
            box(g,37,55,246,74,0x150f31);box(g,37,55,246,2,0x62ecd3);
            print(g,66,67,state?"WIPE OUT":"TIDEPOOL",4,0xffefcc);
            print(g,110,109,"A / ENTER TO RIDE",1,0x72edd8);
        }
        box(g,0,219,320,21,0x110e2d);
        print(g,73,226,"A   JUMP    /    B   HOME",1,0x99e7eb);
        cart_audio_pump(&mix);
        a->present();
    }
}
