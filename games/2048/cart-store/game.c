/* SPDX-License-Identifier: MIT
 * Engine 2 adaptation of ../src/game.rs. Original 2048 by Gabriele Cirulli.
 * All three cart targets are little endian. Exponents encode occupied cells. */
#include "cart_save.h"
#include "cart_audio.h"

struct board {
    uint8_t magic[4],version,won,pad[2];
    uint32_t best,score,moves;
    uint8_t cell[16],reserved[4];
};
_Static_assert(sizeof(struct board)==40,"2048.sav");
static uint32_t rng;
static uint32_t random_word(void){
    rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;
}
static int valid(const struct board *b){
    if(b->magic[0]!='2'||b->magic[1]!='0'||b->magic[2]!='4'||b->magic[3]!='8'||
       b->version!=1||b->won>1)return 0;
    int used=0;
    for(int i=0;i<16;i++){
        if(b->cell[i]>17)return 0;
        used+=b->cell[i]!=0;
    }
    return used;
}
static void spawn(struct board *b){
    unsigned free_cells[16],n=0;
    for(unsigned i=0;i<16;i++)if(!b->cell[i])free_cells[n++]=i;
    if(n){
        unsigned i=free_cells[((uint64_t)random_word()*n)>>32];
        b->cell[i]=random_word()%10==0?2:1;
    }
}
static void reset(struct board *b){
    uint32_t best=b->best;
    *b=(struct board){.magic={'2','0','4','8'},.version=1,.best=best};
    spawn(b);spawn(b);
}
static int index_of(int d,int lane,int k){
    int p=(d==2||d==8)?3-k:k;
    return d<=2?lane+4*p:4*lane+p;
}
static int slide(struct board *b,int d,uint8_t *to){
    int moved=0;
    for(int lane=0;lane<4;lane++){
        int next=0,last=-1;
        for(int k=0;k<4;k++){
            int from=index_of(d,lane,k);
            unsigned e=b->cell[from];
            if(!e)continue;
            b->cell[from]=0;
            int dest;
            if(last>=0&&b->cell[last]==e&&e<17){
                dest=last;last=-1;
                b->score+=1u<<++e;
            }else dest=last=index_of(d,lane,next++);
            b->cell[dest]=e;
            to[from]=dest;
            moved|=dest!=from;
        }
    }
    if(b->score>b->best)b->best=b->score;
    return moved;
}
static int playable(const struct board *b){
    for(int i=0;i<16;i++){
        int e=b->cell[i];
        if(!e||(e<17&&((i%4&&b->cell[i-1]==e)||(i>=4&&b->cell[i-4]==e))))return 1;
    }
    return 0;
}
static const struct cart_level3 *s;
static void box(int x,int y,int w,int h,unsigned c){
    for(int j=y;j<y+h;j++)
        for(int i=x;i<x+w;i++)s->pixels[j*s->stride+i]=c;
}
static void text(int x,int y,const char *str,int z,unsigned c){
    for(;*str;str++,x+=6*z){
        const uint8_t *g=s->base.assets+7*(*str-32);
        for(int j=0;j<7;j++)for(int i=0;i<5;i++)
            if(g[j]&(16>>i))box(x+z*i,y+z*j,z,z,c);
    }
}
static void num(int cx,int cy,unsigned v,int max_width,unsigned c){
    char digits[11];digits[10]=0;
    int n=10;
    do{digits[--n]='0'+v%10;v/=10;}while(v);
    int z=(10-n)*12<=max_width?2:1;
    text(cx-3*z*(10-n),cy-3*z,digits+n,z,c);
}
static void draw(const struct board *b,const struct board *old,const uint8_t *to,
                 unsigned anim,int menu,int won,int error,int undo){
    static const unsigned palette[]={0x25212b,0x342e3c,0x433a4d,0x5e2f4b,
        0x7d2953,0xa32258,0xc55a81,0xe8807f,0xf09b66,0xf2b84b,0xf7d36d,
        0xffe596,0x65a9ef,0x48c78e};
    box(0,0,320,240,0x0d0b10);
    text(12,22,"2048",3,0xf2b84b);
    text(33,68,"SCORE",1,0xb8b2c0);num(48,90,b->score,80,0xffffff);
    text(36,120,"BEST",1,0xb8b2c0);num(48,141,b->best,80,0xf7d36d);
    text(11,184,"A  MENU",1,0xffffff);text(11,201,"B  HOME",1,0xffffff);
    if(error)text(11,220,"SAVE ERROR",1,0xff7777);
    for(int i=0;i<16;i++)box(96+54*(i%4),14+54*(i/4),50,50,palette[0]);
    for(int i=0;i<16;i++){
        unsigned e=(anim?old:b)->cell[i];
        if(!e)continue;
        int j=anim?to[i]:i;
        int x=96+54*(j%4)+(i%4-j%4)*54*(int)anim/100;
        int y=14+54*(j/4)+(i/4-j/4)*54*(int)anim/100;
        box(x,y,50,50,palette[e>13?13:e]);
        num(x+25,y+24,1u<<e,48,e<7?0xffffff:0x0d0b10);
    }
    if(menu||won||!playable(b)){
        box(103,73,198,94,0x17141c);box(103,73,198,3,0xf2b84b);
        text(118,87,won?"2048 REACHED":playable(b)?"PAUSED":"GAME OVER",2,0xffffff);
        if(menu){
            text(118,113,">",1,0xf2b84b);
            text(132,113,menu==1?"CONTINUE":menu==2?"UNDO MOVE":"NEW GAME",1,0xffffff);
            text(118,140,"UP/DOWN  SELECT    A  OK",1,0xb8b2c0);
        }else text(118,129,won?"A  KEEP PLAYING":undo?"A  UNDO OR RESTART":"A  NEW GAME",1,0xf2b84b);
    }
}
int32_t CART_CALL cart_main(const struct cart_api *a){
    if(!cart_has_saves(a))return -1;
    s=(const void*)a;
    if(!s->pixels||s->width!=320||s->height!=240||s->stride<320||s->base.bytes<448)return -1;
    struct board b,old;
    uint8_t to[16];
    rng=cart_engine(a)->clock_us()|1;
    int n=cart_save_read(a,"2048.sav",&b,sizeof b);
    int error=n>=0&&(n!=sizeof b||!valid(&b));
    int dirty=0,menu=0,won=0,undo=0;
    if(error||n<0){b.best=0;reset(&b);dirty=1;}
    struct cart_mixer mix;
    int16_t wave[2048];
    cart_audio_open(&mix,a);
    unsigned anim=0,idle=0;
    for(;;){
        unsigned k=s->pressed,dt=s->delta_us/1000;
        idle+=dt;anim=dt<anim?anim-dt:0;
        int home=s->held&32;
        if(home)k=0;
        if(menu){
            if(k&3){
                do{menu=1+(menu+(k&1?1:0))%3;}
                while((menu==2&&!undo)||(menu==1&&!playable(&b)));
            }
            if(k&16){
                if(menu==2){
                    old.best=b.best;old.won=b.won;b=old;undo=0;dirty=1;
                }else if(menu==3){reset(&b);undo=0;dirty=1;}
                menu=0;anim=0;
            }
        }else if(k&16){
            if(won)won=0;
            else menu=playable(&b)?1:undo?2:3;
        }else if(!won&&(k&15)&&playable(&b)){
            struct board trial=b;
            uint8_t path[16]={0};
            if(slide(&trial,k&-k,path)){
                for(int i=0;i<16;i++)to[i]=path[i];
                old=b;b=trial;undo=1;anim=100;idle=0;dirty=1;b.moves++;
                spawn(&b);
                for(int i=0;i<16;i++)if(!b.won&&b.cell[i]>=11)b.won=won=1;
                if(mix.host){
                    cart_audio_stop(&mix,0);
                    int pitch=b.score>old.score?3:1;
                    for(int i=0;i<2048;i++){
                        int x=i*pitch&127;
                        wave[i]=((x<64?x:127-x)-32)*(2048-i)/16;
                    }
                    cart_audio_play(&mix,0,wave,2048,192,192,0);
                }
            }
        }
        if(dirty&&!error&&(home||idle>=500)){
            error=cart_save_write(a,"2048.sav",&b,sizeof b)!=0;
            dirty=0;
        }
        if(home){cart_audio_close(&mix);return 0;}
        draw(&b,&old,to,anim,menu,won,error,undo);
        cart_audio_pump(&mix);
        a->present();
    }
}
