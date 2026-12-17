/* SPDX-License-Identifier: MIT
 * Portable whole-file saves for Engine 2.0 native carts. */
#pragma once
#include "dual.h"
#define CART_SAVE_MAX 4096u
static inline int cart_has_saves(const struct cart_api *api){
    const struct cart_engine2 *e=cart_engine(api);
    return e&&(api->features&CART_SAVE)&&e->save_read&&e->save_write;
}
static inline int cart_save_key(const char *key){
    if(!key||!*key)return 0;
    for(unsigned i=0;key[i];i++){
        char c=key[i];
        if(i>=31||!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
                    c=='-'||c=='_'||(i&&c=='.')))return 0;
    }
    return 1;
}
/* Returns full size even when truncated, or a negative error. */
static inline int cart_save_read(const struct cart_api *api,const char *key,void *out,uint32_t cap){
    if(!cart_has_saves(api)||!cart_save_key(key)||!out)return -1;
    return cart_engine(api)->save_read(key,out,cap);
}
/* Returns zero on success, negative on error. */
static inline int cart_save_write(const struct cart_api *api,const char *key,const void *data,uint32_t n){
    if(!cart_has_saves(api)||!cart_save_key(key)||!data||n>CART_SAVE_MAX)return -1;
    return cart_engine(api)->save_write(key,data,n);
}
