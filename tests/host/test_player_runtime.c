/* Canonical one-based helpers and legacy zero-based game slots. MIT. */
#define PIN_ALLOW_DIRECT_INPUT 1   /* a fake kernel */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
const struct pin_abi *__pin_abi;
const struct pin_boot *pin_boot_info(void){return 0;}   /* no INP1 here (OS 7.2 text / deadzone: test_input_text.c) */
static struct pin_player_state state[8];
static struct pin_event events[8];static int ne,denied,pause_event;
void pin_yield(void){}
static int poll(struct pin_event*out,uint32_t max){if(pause_event){*out=(struct pin_event){.type=pause_event==2?PIN_EV_PAUSED:PIN_EV_RESUMED};pause_event--;return 1;}int n=ne<(int)max?ne:(int)max;memcpy(out,events,n*sizeof*out);ne=0;return n;}
static int snapshot(uint32_t p,struct pin_player_state*out){assert(p<8&&out->size==112);if(denied)return PIN_E_ACCES;*out=state[p];return 0;}
static int old_pad(uint32_t p,struct pin_pad_state*out){memset(out,0,sizeof*out);if(p>=4)return PIN_E_INVAL;if(p==0||p==3){out->kind=PIN_PAD_KIND_PS4;out->buttons=1;}return 0;}
int main(void){
 assert(PIN_PAD_SLOTS==8);assert(!pin_player_count());pin_player_update();assert(!pin_player_count());
 struct pin_abi abi={.size=sizeof abi,.event_poll=poll,.input_player=snapshot,.input_pad=old_pad};__pin_abi=&abi;
 for(int i=0;i<8;i++){state[i].size=112;state[i].devices=1;state[i].flags=PIN_PLAYER_F_PAD;state[i].buttons=1u<<i;state[i].axis[0]=100+i;}
 state[7].flags=7;state[7].devices=4;state[7].keys[0]=1u<<4;state[7].mouse_buttons=1;state[7].mouse_x=1000;
 pin_input_update();assert(pin_player_count()==8);
 for(int i=0;i<8;i++)assert(pin_player_connected(i+1)&&pin_player_pad_pressed(i+1,i)&&pin_player_axis(i+1,0)==100+i);
 assert(pin_player_key_pressed(8,4)&&pin_player_mouse_pressed(8,0)&&!pin_player_mouse_dx(8));
 pin_input_update();assert(!pin_player_pad_pressed(8,7)&&!pin_player_key_pressed(8,4));state[7].mouse_x+=42;state[7].mouse_y-=3;state[7].mouse_wheel++;
 pin_input_update();assert(pin_player_mouse_dx(8)==42&&pin_player_mouse_dy(8)==-3&&pin_player_mouse_wheel(8)==1);
 memset(&state[7],0,sizeof state[7]);pin_input_update();assert(!pin_player_connected(8)&&pin_player_count()==7&&pin_player_key_released(8,4)&&pin_player_pad_released(8,7)&&pin_player_mouse_released(8,0)&&!pin_player_mouse_dx(8));
 state[7].devices=1;state[7].flags=PIN_PLAYER_F_MOUSE;state[7].mouse_x=9000;pin_input_update();assert(!pin_player_mouse_dx(8));state[7].mouse_x+=9;pin_input_update();assert(pin_player_mouse_dx(8)==9);
 denied=1;pin_input_update();assert(!pin_player_count());denied=0;state[7].mouse_x+=5000;pin_input_update();assert(!pin_player_mouse_dx(8));
 pause_event=2;state[7].mouse_x+=100;pin_input_update();assert(!pin_player_mouse_dx(8));state[7].mouse_x+=100;pin_input_update();assert(!pin_player_mouse_dx(8));
 // Sparse player numbers1,2,4 count three, despite many devices on P2.
 memset(state,0,sizeof state);for(int i=0;i<8;i++)state[i].size=112;
 state[0].devices=1;state[0].flags=1;state[1].devices=5;state[1].flags=7;state[3].devices=2;state[3].flags=1;
 state[1].buttons=1;state[1].keys[0]=1u<<4;state[1].mouse_buttons=1;
 pin_input_update();assert(pin_player_count()==3&&pin_player_connected(1)&&pin_player_connected(2)&&pin_player_connected(4)&&!pin_player_connected(3));
 assert(pin_player_pad_down(2,0)&&pin_player_key_down(2,4)&&pin_player_mouse_down(2,0));
 struct pin_player_state out;assert(!pin_player_get(2,&out)&&out.devices==5);
 const int invalid[]={INT_MIN,-1,0,9,INT_MAX};
 for(unsigned i=0;i<sizeof invalid/sizeof invalid[0];i++){int p=invalid[i];assert(!pin_player_connected(p)&&!pin_player_pad_down(p,0)&&!pin_player_pad_pressed(p,0)&&!pin_player_pad_released(p,0)&&!pin_player_key_down(p,4)&&!pin_player_key_pressed(p,4)&&!pin_player_key_released(p,4)&&!pin_player_mouse_down(p,0)&&!pin_player_mouse_pressed(p,0)&&!pin_player_mouse_released(p,0)&&!pin_player_axis(p,0)&&!pin_player_mouse_dx(p)&&!pin_player_mouse_dy(p)&&!pin_player_mouse_wheel(p)&&pin_player_get(p,&out)==PIN_E_INVAL);}
 assert(pin_player_get(1,0)==PIN_E_INVAL&&!pin_player_pad_down(1,32)&&!pin_player_key_down(1,256)&&!pin_player_axis(1,6));
 // New legacy-event cache includes slot7=P8 without remapping argument0.
 events[0]=(struct pin_event){.type=PIN_EV_DEVICE_ADDED,.device=8,.code=PIN_PAD_KIND_PS4};events[1]=(struct pin_event){.type=PIN_EV_PAD_BUTTON,.device=8,.code=0,.value=1};ne=2;pin_input_update();assert(pin_pad_connected(7)&&pin_pad_pressed(7,0));
 // Older kernels have no assignment inventory: P1 keyboard fallback plus pads0/3.
 abi.size=1216;events[0]=(struct pin_event){.type=PIN_EV_KEY_DOWN,.code=4};ne=1;pin_input_update();assert(pin_player_key_down(1,4)&&pin_player_pad_down(1,0)&&pin_player_pad_down(4,0)&&pin_player_count()==2);for(int i=5;i<=8;i++)assert(!pin_player_connected(i));
 abi.input_pad=0;pin_input_update();assert(pin_player_count()==1&&pin_player_connected(1));
 puts("one-based players: sparse/duplicate count, combined input,8players/legacy slots, invalid bounds, edges, reconnect/pause and old-ABI fallback passed");
}
