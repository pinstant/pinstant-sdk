/* SPDX-License-Identifier: MIT
 * Dusk Run. All state belongs to this launch. The font and vehicle sprites
 * are read from a single shared sheet in the cartridge. */
#include "dual.h"
typedef struct cart_level2 Game;
static void box(const Game *g,int x,int y,int w,int h,unsigned c){
    g->v1.rect(x,y,w,h,(c<<8)|255);
}
static void text(const Game *g,int x,int y,const char *s,int z,unsigned c){
    while(*s){
        const uint8_t *glyph=g->assets+(*s++-32)*7;
        for(int j=0;j<7;j++)for(int i=0;i<5;i++)
            if(glyph[j]&(16>>i))box(g,x+i*z,y+j*z,z,z,c);
        x+=6*z;
    }
}
static void number(const Game *g,int x,int score){
    char str[4]={'0'+score/100%10,'0'+score/10%10,'0'+score%10,0};
    text(g,x,10,str,2,0xfff3d6);
}
static void car(const Game *g,int x,int y,int z,int rival){
    const uint8_t *sprite=g->assets+448+(rival?120:0);
    const unsigned palette[]={0,0x0a0d25,0xff426d,0xff9653,0x332251,0xfff3b4,0x63fff6,0x158fc2};
    box(g,x-7*z,y+3*z,14*z,2*z,0x120f27);
    for(int j=0;j<8;j++)for(int i=0;i<15;i++){
        unsigned p=sprite[15*j+i];
        if(p && p<8)box(g,x+(i-7)*z,y+(j-4)*z,z,z,palette[p]);
    }
}
static void road(const Game *g,unsigned t){
    for(int i=0;i<25;i++)box(g,0,i*4,320,4,0x171334+0x070103*i);
    for(unsigned i=0;i<48;i++)box(g,(i*139)%319,(i*37)%54,1,1,0xffbcd5);
    for(int y=-30;y<=30;y++){
        int w=30;while(w*w+y*y>900)--w;
        if(y<3 || y%5<3)box(g,160-w,62+y,2*w,1,0xffde77-0x000201*(y+30));
    }
    for(int x=0;x<320;x+=4){
        int h=9+((x*73)^((x/21)*17))%22;
        box(g,x,98-h,4,h,0x582353);
    }
    for(int x=0;x<320;x+=10){
        int h=5+(x*47)%23;
        box(g,x,100-h,10,h,0x211938);
        for(int y=103-h;y<97;y+=5)box(g,x+2,y,3,1,0xff6891);
    }
    box(g,0,98,320,142,0x201133);
    for(int j=0;j<142;j++){
        int w=22+j;
        int stripe=(((j*j)>>6)-(int)t/2)&31;
        if(stripe<2)box(g,0,98+j,320,1,0x7c234c);
        box(g,160-w-5,98+j,2*w+10,1,stripe<16?0xff516d:0xffc58e);
        box(g,160-w,98+j,2*w,1,0x302442);
        if(stripe<16)for(int sign=-1;sign<=1;sign+=2)
            box(g,160+sign*w/3,98+j,1+j/50,1,0xc9a2c3);
    }
}
int32_t CART_CALL cart_main(const struct cart_api *a){
    const Game *g=(const void*)a;
    if(a->size<sizeof *g || g->bytes!=688)return -1;
    unsigned t=0,prev=0,run=0,score=0,best=0,state=0;
    int lane=0;
    for(;;){
        unsigned keys=a->buttons(),edge=keys&~prev;prev=keys;
        if(keys&32)return 0;
        if(state!=1 && (edge&16)){state=1;run=score=0;lane=0;}
        if(state==1){
            if((edge&4)&&lane>-1)lane--;
            if((edge&8)&&lane<1)lane++;
            run+=3+(score>7)+(score>18);
            if(run>=144){run-=144;score++;if(score>best)best=score;}
        }
        road(g,t++);
        int other=(int)(((score*17+score/3+1)%7)%3)-1;
        if(state){
            int j=(run*run)/144;
            car(g,160+other*(22+j)*2/3,100+j,1+j/46,1);
            if(state==1&&j>72&&j<113&&other==lane)state=2;
        }
        car(g,160+lane*78,194,3,0);
        box(g,0,0,320,32,0x120f27);
        text(g,10,10,"PASS",2,0x62fff6);number(g,64,score);
        text(g,213,10,"BEST",2,0xff7788);number(g,271,best);
        if(state!=1){
            box(g,69,102,182,45,0x100d24);
            box(g,69,102,182,2,0xff6082);
            text(g,90,110,state?"CRASHED!":"DUSK RUN",3,0xffeda7);
            text(g,87,135,"A / ENTER TO START",1,0x65f9fa);
            text(g,206,135,"V1",1,0xff6082);
        }
        text(g,67,226,"LEFT / RIGHT   STEER     B   EXIT",1,0xffead1);
        a->present();
    }
}
