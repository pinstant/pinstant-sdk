/* SPDX-License-Identifier: MIT
 * Named views into the signed shared data. Valid until cart_main returns. */
#pragma once
#include "dual.h"
static inline uint32_t cart_asset_word(const uint8_t *p){
    return p[0]|p[1]<<8|p[2]<<16|(uint32_t)p[3]<<24;
}
static inline const uint8_t *cart_asset(const struct cart_level2 *game,
                                         const char *name,uint32_t *size){
    if(size)*size=0;
    if(!game||!name||!*name||!game->assets||game->bytes<16)return NULL;
    const uint8_t *end=game->assets+game->bytes-16;
    uint32_t count=cart_asset_word(end+4),table=cart_asset_word(end+8),base=cart_asset_word(end+12);
    if(cart_asset_word(end)!=0x31534150u||base>table||table>game->bytes-16||
       (table|base)%16||count!=(game->bytes-16-table)/64||(game->bytes-16-table)%64)return NULL;
    for(uint32_t i=0;i<count;i++){
        const uint8_t *item=game->assets+table+64*i;
        unsigned j=0;
        while(j<56&&name[j]&&item[j]==(uint8_t)name[j])j++;
        if(j==56||name[j]||item[j])continue;
        uint32_t offset=cart_asset_word(item+56),n=cart_asset_word(item+60);
        if(offset%16||offset<base||offset>table||!n||n>table-offset)return NULL;
        if(size)*size=n;
        return game->assets+offset;
    }
    return NULL;
}
