/* rc14 group wrapper guards and argument forwarding. MIT. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <pinstant/pin_audio.h>
const struct pin_abi *__pin_abi;
static int calls;
static int set(uint32_t group,uint32_t op,int32_t value,uint32_t ramp)
{assert(group==PIN_AUDIO_GROUP_MUSIC && op==PIN_AUDIO_GROUP_DUCK && value==32768 && ramp==125);calls++;return PIN_E_INVAL;}
int main(void) {
 struct pin_abi a={0};
 assert(offsetof(struct pin_abi,audio_group_set)==16+8*149);
 assert(pin_audio_group_set(1,3,32768,125)==PIN_E_NOSYS);
 __pin_abi=&a;a.size=16+8*149;
 assert(pin_audio_group_set(1,3,32768,125)==PIN_E_NOSYS);
 a.audio_group_set=set;a.size=offsetof(struct pin_abi,audio_group_set)+sizeof a.audio_group_set-1;
 assert(pin_audio_group_set(1,3,32768,125)==PIN_E_NOSYS && !calls);
 a.size=sizeof a;assert(pin_audio_group_set(1,3,32768,125)==PIN_E_INVAL && calls==1);
 a.audio_group_set=0;assert(pin_audio_group_set(1,3,32768,125)==PIN_E_NOSYS);
 puts("audio groups: rc13/truncated/null guards, entry149, argument/error forwarding passed");
}
