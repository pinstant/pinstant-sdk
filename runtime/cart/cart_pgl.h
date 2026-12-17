/* SPDX-License-Identifier: MIT */
#pragma once
#include "dual.h"
/* Top-left pixel rectangle, 0xRRGGBBAA tint. Texture 0 selects solid fill. */
static inline int cart_quad(const struct cart_level4 *g,float x,float y,float w,float h,
                            uint32_t color,unsigned texture,unsigned flags){
    float l=x*2/g->surface.width-1,r=(x+w)*2/g->surface.width-1;
    float t=1-y*2/g->surface.height,b=1-(y+h)*2/g->surface.height;
    struct cart_vertex v[6];
    for(int i=0;i<6;i++){
        int u=i==1||i==2||i==4,a=i==2||i>=4;
        v[i]=(struct cart_vertex){u?r:l,a?b:t,0,1,u,a,(color>>24)/255.f,
            ((color>>16)&255)/255.f,((color>>8)&255)/255.f,(color&255)/255.f};
    }
    return g->draw(v,6,texture,flags);
}
