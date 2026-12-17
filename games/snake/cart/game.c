/* SPDX-License-Identifier: MIT */
#include "dual.h"
#define SNAKE_CART
#include "../src/board_state.h"
static void memset(void *p,int c,size_t n){
    unsigned char *dst=p;
    while(n--)*dst++=c;
}
static void memmove(void *p,const void *q,size_t n){
    unsigned char *d=p;const unsigned char *s=q;
    if((uintptr_t)d>(uintptr_t)s){while(n){--n;d[n]=s[n];}}
    else for(size_t i=0;i<n;i++)d[i]=s[i];
}
#include "../src/rules.h"
static const struct cart_level3 *screen;
#ifdef SNAKE_PGL
static const struct cart_level4 *graphics;
static int drawing;
#include "cart_save.h"
#ifdef SNAKE_STORE
#include "../cart-store/services.h"
#else
struct stats {uint32_t format,best,rounds;};
static struct stats record;
static int dirty,save_error;
static void load_stats(const struct cart_api *api){
    struct stats prior;
    record=(struct stats){1,0,0};
    dirty=save_error=0;
    int n=cart_save_read(api,"snake.dat",&prior,sizeof prior);
    if(n==(int)sizeof prior&&prior.format==1)record=prior;
    else if(n>=0)save_error=1;
}
static void checkpoint(const struct cart_api *api){
    if(dirty&&!save_error&&cart_has_saves(api)){
        save_error=cart_save_write(api,"snake.dat",&record,sizeof record)!=0;
        dirty=0;
    }
}
#endif
#endif
static void box(int x,int y,int w,int h,unsigned color){
#ifdef SNAKE_PGL
    if(drawing){
        cart_quad(graphics,x,y,w,h,(color<<8)|255,0,0);
        return;
    }
#endif
    for(int j=0;j<h;j++){
        unsigned *row=screen->pixels+(y+j)*screen->stride+x;
        for(int i=0;i<w;i++)row[i]=color;
    }
}
static void label(int x,int y,const char *s,int z,unsigned color){
    while(*s){
        const uint8_t *glyph=screen->base.assets+7*(*s++-32);
        for(int j=0;j<7;j++)for(int k=0;k<5;k++)
            if(glyph[j]&(16>>k))box(x+k*z,y+j*z,z,z,color);
        x+=6*z;
    }
}
static void fruit(struct cell c,unsigned color){
    if(c.x<0)return;
    int x=11+c.x*10,y=43+c.y*10;
    box(x+1,y,6,8,color);box(x,y+1,8,6,color);box(x+1,y+1,2,2,0xffecd4);
}
#define DRAW_HUD() do { \
    label(11,14,"SNAKE",2,0x8ef5c2); \
    label(193,18,"SCORE",1,0xc8bdd8); \
    char score[7]={0}; \
    for(int i=5,v=G.score;i>=0;--i,v/=10)score[i]='0'+v%10; \
    label(240,14,score,2,0xffd485); \
} while(0)
static void draw(int state){
#ifdef SNAKE_PGL
    drawing=graphics->begin(0x12111bff);
    box(8,40,304,164,0x413852);
    cart_quad(graphics,10,42,300,160,0xffffffff,1,0);
#else
    box(0,0,320,240,0x12111b);
    DRAW_HUD();
    box(8,40,304,164,0x413852);
    for(int j=0;j<GH;j++)for(int i=0;i<GW;i++)
        box(10+i*10,42+j*10,10,10,(i+j)%2?0x211f31:0x242235);
#endif
    fruit(G.food,0xff547a);
    if(G.bonus_t>0){
        fruit(G.bonus,0xffc45a);
        box(10,205,(int)(G.bonus_t*42),2,0xffc45a);
    }
    for(int i=G.len-1;i>=0;i--){
        int x=10+G.body[i].x*10,y=42+G.body[i].y*10;
        box(x,y,9,9,i?0x45c794:0x96fcd1);
        if(!i)for(int d=-2;d<=2;d+=4)
            box(x+4+2*DX[G.dir]+d*DY[G.dir],y+4+2*DY[G.dir]+d*DX[G.dir],2,2,0x123339);
    }
#ifdef SNAKE_PGL
    drawing=0;
    if(!graphics->finish())return;
    DRAW_HUD();
    char best[7]={0};
    for(unsigned i=6,v=record.best;i;v/=10)best[--i]='0'+v%10;
    label(90,18,save_error?"SAVE ERR":"BEST",1,0xc8bdd8);
    if(!save_error)label(124,18,best,1,0x8ef5c2);
#endif
    if(state!=ST_PLAY){
        box(57,88,206,66,0x100f1b);box(57,88,206,2,0x84efc0);
        label(88,102,state==ST_TITLE?"SNAKE   ":state==ST_PAUSE?"PAUSED":"GAME OVER",3,0xfdf5ed);
        label(109,135,state==ST_PAUSE?"A / ENTER RESUME":"A / ENTER START",1,0xffbe78);
    }
    label(34,219,"D PAD  STEER      A  PAUSE      B  HOME",1,0xbcb2cc);
}
int32_t CART_CALL cart_main(const struct cart_api *api){
    if(api->level<3||api->size<sizeof *screen)return -1;
    screen=(const void*)api;
#ifdef SNAKE_PGL
    if(cart_sdl_init(api))return -1;
    load_stats(api);
    uint32_t last=SDL_GetTicks();
    graphics=(const void*)api;
    unsigned board[GW*GH];
    for(int j=0;j<GH;j++)for(int i=0;i<GW;i++)
        board[j*GW+i]=((i+j)&1)?0xff311f21:0xff352224;
    if(!graphics->texture(1,GW,GH,board))return -1;
#endif
    if(screen->base.bytes<448||screen->width!=320||screen->height!=240)return -1;
    int state=ST_TITLE;
    new_game(0);
#ifdef SNAKE_STORE
    struct cart_mixer mix;
    int16_t wave[4096];
    cart_audio_open(&mix,api);
#endif
    for(;;){
        unsigned k=screen->pressed;
#ifdef SNAKE_PGL
        uint32_t now=SDL_GetTicks(),elapsed=now-last;
        last=now;
#endif
        if(screen->held&32){
#ifdef SNAKE_PGL
            checkpoint(api);
#ifdef SNAKE_STORE
            cart_audio_close(&mix);
#endif
#endif
            return 0;
        }
        if(k&16){
#ifdef SNAKE_STORE
            effect(&mix,wave,2);
#endif
            if(state==ST_PLAY)state=ST_PAUSE;
            else{
                if(state!=ST_PAUSE){
                    new_game(0);
#ifdef SNAKE_PGL
#ifndef SNAKE_STORE
                    record.rounds++;dirty=1;
#endif
#endif
                }
                state=ST_PLAY;
            }
        }
        if(state==ST_PLAY){
#ifdef SNAKE_STORE
            int old_score=G.score;
#endif
            if(k&1)turn(DIR_UP);
            if(k&2)turn(DIR_DOWN);
            if(k&4)turn(DIR_LEFT);
            if(k&8)turn(DIR_RIGHT);
#ifdef SNAKE_PGL
            float dt=(elapsed>200?200:elapsed)*0.001f;
#else
            float dt=(screen->delta_us>200000?200000:screen->delta_us)*0.000001f;
#endif
            G.step_t+=dt;
            while(G.alive&&G.step_t>=G.step){G.step_t-=G.step;step();}
            if(G.bonus_t>0)G.bonus_t-=dt;
#ifdef SNAKE_PGL
            if((unsigned)G.score>record.best){record.best=G.score;dirty=1;}
#ifdef SNAKE_STORE
            if(!G.alive){
                if(record.rounds<0x7fffffff)record.rounds++;
                if(record.total_food<=0x7fffffffu-G.eaten)record.total_food+=G.eaten;
                dirty=1;
                effect(&mix,wave,1);
            }else if(G.score!=old_score)effect(&mix,wave,G.score-old_score>10?4:3);
#endif
            if(!G.alive)checkpoint(api);
#endif
            if(!G.alive)state=ST_OVER;
        }
        draw(state);
#ifdef SNAKE_STORE
        cart_audio_pump(&mix);
#endif
        api->present();
    }
}
