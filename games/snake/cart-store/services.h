/* SPDX-License-Identifier: MIT
 * The published game has a different ID and disk format from Snake Pocket.
 * Keep its SNK1 layout so the native player can still read the save. */
#define SNK1 0x314b4e53u
struct stats {uint32_t format,best,rounds,total_food;};
static struct stats record;
static int dirty,save_error;
static void load_stats(const struct cart_api *api){
    struct stats old;
    record=(struct stats){SNK1,0,0,0};
    dirty=save_error=0;
    int n=cart_save_read(api,"snake.sav",&old,sizeof old);
    if(n==(int)sizeof old && old.format==SNK1 && old.best<=0x7fffffff &&
       old.rounds<=0x7fffffff && old.total_food<=0x7fffffff)record=old;
    else if(n>=0)save_error=1;
}
static void checkpoint(const struct cart_api *api){
    if(dirty&&!save_error&&cart_has_saves(api)){
        save_error=cart_save_write(api,"snake.sav",&record,sizeof record)!=0;
        dirty=0;
    }
}
static void effect(struct cart_mixer *mix,int16_t *wave,int pitch){
    if(!mix->host)return;
    cart_audio_stop(mix,0);
    for(int i=0;i<4096;i++){
        int x=i*pitch&127;
        wave[i]=((x<64?x:127-x)-32)*(4096-i)/32;
    }
    cart_audio_play(mix,0,wave,4096,192,192,0);
}
