/* SPDX-License-Identifier: MIT */
#include "dual.h"
#include "cart_sdl.h"
typedef struct cart_vertex V;
static void text(const struct cart_level3 *s,int x,int y,const char *msg,unsigned rgb){
    for(;*msg;msg++,x+=6){
        const uint8_t *p=s->base.assets+7*(*msg-32);
        for(int j=0;j<7;j++)for(int i=0;i<5;i++)
            if(p[j]&(16>>i))s->pixels[(y+j)*s->stride+x+i]=rgb;
    }
}
int32_t CART_CALL cart_main(const struct cart_api *a){
    if(cart_sdl_init(a))return -1;
    const struct cart_level4 *g=(const void*)a;
    const struct cart_level3 *s=&g->surface;
    if(s->base.bytes<448)return -1;
    uint32_t *tex=SDL_malloc(32*32*sizeof *tex);
    if(!tex)return -2;
    for(int y=0;y<32;y++)for(int x=0;x<32;x++){
        unsigned c=(x/8+y/8)%2?0xffab5534:0xffe8cf42;
        if(x<1||x>30||y<1||y>30)c=0xfff6ffdc;
        if(x>=10&&x<=21&&y>=10&&y<=21)c=0xff452817;
        if((x==14&&y>=12&&y<=19)||((y==12||y==16)&&x>=14&&x<=17)||
            (x==18&&y>=13&&y<=15))c=0xff6abdff;
        tex[y*32+x]=c;
    }
    int uploaded=g->texture(1,32,32,tex);
    SDL_free(tex);
    if(!uploaded)return -2;
    float sn=.6f,cs=.8f;
    int pause=0;
    static const unsigned char faces[][4]={{0,1,3,2},{5,4,6,7},{4,0,2,6},{1,5,7,3},{4,5,1,0},{2,3,7,6}};
    static const int order[]={0,1,2,0,2,3};
    while(!(s->held&32)){
        if(s->pressed&16)pause=!pause;
        float step=(s->held&4)?-.06f:(s->held&8)?.06f:pause?0:.022f;
        float x=cs-step*sn,y=sn+step*cs,k=1.5f-.5f*(x*x+y*y);
        cs=x*k;sn=y*k;
        V v[36];
        for(int f=0;f<6;f++)for(int j=0;j<6;j++){
            int q=order[j],i=faces[f][q];
            float u=(i&1)?1:-1,h=(i&2)?-1:1,z=(i&4)?1:-1;
            float rx=u*cs+z*sn,rz=z*cs-u*sn;
            float ry=h*.8660254f-rz*.5f,w=4.4f+rz*.8660254f+h*.5f;
            float light=1.f-.11f*(f/2);
            v[6*f+j]=(V){1.36f*rx,1.81f*ry,w-4,w,q==1||q==2,q>=2,light,light,light,1};
        }
        if(!g->begin(0x10142aff)||!g->draw(v,36,1,CART_DEPTH))return -3;
        if(g->finish()){
            text(s,12,11,"PINSTANT / PGL",0x63efd6);
            text(s,264,11,pause?"PAUSED":"PRISM",0xffc98d);
            text(s,44,222,"LEFT / RIGHT   SPIN    A   HOLD    B   HOME",0xc1cbe5);
        }
        a->present();
    }
    return 0;
}
