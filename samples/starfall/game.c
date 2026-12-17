/* SPDX-License-Identifier: MIT
 * Starfall. Catch starlight and dodge the broken moons. */
#include "dual.h"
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
static __attribute__((always_inline)) inline void star(const Game *g,int x,int y,int r){
    for(int j=-r;j<=r;j++){
        int a=j<0?-j:j;
        int w=(r-a)*(r-a)/r;
        box(g,x-w,y+j,2*w+1,1,a<3?0xfff3be:0xffb247);
    }
}
static void sky(const Game *g,unsigned t){
    for(int j=0;j<30;j++)box(g,0,j*8,320,8,0x090e2b+j*0x010205);
    for(unsigned i=0;i<77;i++){
        int x=(i*113+11)%320,y=(i*83+(t>>(1+(i&3))))%240;
        if(i%19==0)star(g,x,y,2);
        else box(g,x,y,1,1,i%2?0x5783bb:0x94d5f1);
    }
    for(int j=-23;j<=23;j++){
        int w=23;
        while(w*w+j*j>529)w--;
        box(g,263-w,66+j,2*w+1,1,j<0?0x5994cc:0x3473b6);
        if(j>-12&&j<10)box(g,263-w,66+j,2*w+1,1,0x4c83c9);
    }
    for(int i=-39;i<40;i++){
        if(i<-19||i>19||i<0)box(g,263+i,66-i/3,1,3,0xaddefc);
    }
    for(int x=0;x<320;x+=4){
        int h=8+((x*13)^(x/8))%14;
        box(g,x,230-h,4,h+10,0x132558);
    }
}
static void ship(const Game *g,int x){
    for(int i=-13;i<=13;i++){
        int k=i<0?-i:i;
        box(g,x+i,190+k,1,16-k/2,k<4?0x74faf6:0x38abde);
    }
    box(g,x-3,195,7,8,0x102554);
    box(g,x-2,197,5,3,0xf6ffed);
    box(g,x-6,206,13,3,0x092844);
    box(g,x-4,209,9,4,0xfe786c);
    box(g,x-2,209,5,7,0xffd99b);
}
static void rock(const Game *g,int x,int y){
    for(int j=-7;j<=7;j++){
        int a=j<0?-j:j,w=a>4?11-a:8;
        box(g,x-w,y+j,2*w,1,0xff5275);
    }
    box(g,x-5,y-5,5,5,0x911f62);box(g,x+1,y+2,4,4,0x99164c);
}
int32_t CART_CALL cart_main(const struct cart_api *a){
    const Game *g=(const void*)a;
    if(a->size<sizeof *g||g->bytes!=448)return -1;
    struct item {int x,y,bad;} items[4];
    unsigned state=0,t=0,round=0,score=0,record=0,lives=3,last=0,flash=0;
    int x=160;
    for(;;){
        unsigned keys=a->buttons(),edge=keys&~last;last=keys;
        if(keys&32)return 0;
        if(state!=1 && (edge&16)){
            round=score=flash=0;x=160;lives=3;state=1;
            for(int i=0;i<4;i++)items[i]=(struct item){160+i*37,28-69*i,i==2};
        }
        sky(g,t++);
        if(state==1){
            if((keys&4)&&x>18)x-=5;
            if((keys&8)&&x<302)x+=5;
            for(int i=0;i<4;i++){
                struct item *p=&items[i];
                p->y+=2+(round>10)+(round>25);
                if(p->y>15){
                    if(p->bad)rock(g,p->x,p->y);
                    else star(g,p->x,p->y,8);
                }
                int hit=p->y>=186&&p->y<=210&&p->x>=x-18&&p->x<=x+18;
                if(hit||p->y>219){
                    if(hit && !p->bad){
                        if(++score>record)record=score;
                        flash=5;
                    }else if(hit || !p->bad){
                        flash=0;
                        if(!--lives){state=2;break;}
                    }
                    ++round;
                    p->x=24+(round*73+round*round*7)%272;
                    p->bad=round%3==0;p->y=-56;
                }
            }
        }
        if(flash){box(g,x-18,216,36,2,0xffdd67);--flash;}
        ship(g,x);
        box(g,0,0,320,32,0x080e27);
        print(g,9,10,"STARS",2,0x71eef2);number(g,76,score);
        print(g,210,10,"BEST",2,0x82a6f4);number(g,268,record);
        for(unsigned i=0;i<lives;i++)star(g,143+i*15,16,5);
        if(state!=1){
            box(g,49,78,222,90,0x07102c);
            box(g,49,78,222,2,0x61fcde);
            print(g,66,91,state?"RUN OVER":"STARFALL",4,0xf9f9db);
            print(g,77,129,"CATCH GOLD   DODGE RED",1,0xffb971);
            print(g,86,148,"A / ENTER TO START",1,0x73fff4);
            star(g,223,150,5);
        }
        box(g,0,222,320,18,0x080e27);
        print(g,70,228,"LEFT / RIGHT   MOVE    B   EXIT",1,0xa7ccf9);
        a->present();
    }
}
