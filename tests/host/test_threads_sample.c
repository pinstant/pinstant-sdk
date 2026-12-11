// SDK header discovery and the actual sample against an explicit API mock.
// Real concurrent/lifecycle tests live in console test/appthreads_host.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_threads.h>
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

_Static_assert(sizeof(struct pin_thread_caps)==24,"caps wire layout");
_Static_assert(sizeof(struct pin_thread_desc)==48,"descriptor wire layout");
_Static_assert(offsetof(struct pin_threads_api,clock_us)==96,"PTH1 original prefix");
_Static_assert(offsetof(struct pin_threads_api,gpu_wait)==136,"PTH1 minor-4 prefix");
_Static_assert(sizeof(struct pin_threads_api)==144,"PTH1 minor-5 wire layout");
_Static_assert(offsetof(struct pin_thread_desc,stack)==24,"stack wire offset");
static struct pin_threads_api api;
static unsigned context,created,freed,yields;
static void *allocated[2];
static unsigned allocations;
static int values[2];
static void *tls[3];
static const char *mode;
void *__real_malloc(size_t size);
void __real_free(void *pointer);
void *__wrap_malloc(size_t size){assert(!context&&allocations<2);return allocated[allocations++]=__real_malloc(size);}
void __wrap_free(void *pointer){
    assert(!context);freed++;
    for(unsigned i=0;i<allocations;i++)if(allocated[i]==pointer)allocated[i]=0;
    __real_free(pointer);
}
static int query(struct pin_thread_caps *out){assert(!context);*out=(struct pin_thread_caps){24,7,2,16,16384};return 0;}
static int create(const struct pin_thread_desc *desc,uint64_t *handle){
    assert(!context&&desc->size==48&&desc->stack_size==65536&& !((uintptr_t)desc->stack&15));
    if(!strcmp(mode,"none")||(!strcmp(mode,"one")&&created==1))return PIN_E_BUSY;
    if(!strcmp(mode,"create-error")&&created==1)return PIN_E_INVAL;
    unsigned index=created++;context=index+1;tls[context]=desc->tls;
    values[index]=desc->entry(desc->arg);context=0;*handle=index+1;return 0;
}
static int join(uint64_t handle,int *out,uint64_t timeout){
    assert(!context&&handle&&handle<=created&&timeout==2000000);
    if(!strcmp(mode,"timeout"))return PIN_E_TIMEDOUT;
    *out=values[handle-1];return 0;
}
static int checkpoint(void){assert(context);yields++;return 0;}
static void *get_tls(void){return tls[context];}
static const struct pin_abi *discover(uint32_t major,uint32_t size){
    assert(major==PIN_THREADS_ABI&&(size==sizeof(api)||size==offsetof(struct pin_threads_api,gpu_wait)));
    if(!strcmp(mode,"legacy4")&&size>offsetof(struct pin_threads_api,gpu_wait))return 0;
    return !strcmp(mode,"unsupported")?0:(const struct pin_abi*)&api;
}
static struct pin_boot boot={.magic=PIN_BOOT_MAGIC,.size=sizeof(boot),.get_abi=discover};
const struct pin_boot *pin_boot_info(void){return &boot;}
void pin_log(const char *format,...){
    assert(!context);va_list args;va_start(args,format);vprintf(format,args);va_end(args);puts("");
}
int main(int argc,char **argv){
    assert(argc==2);mode=argv[1];
    api=(struct pin_threads_api){.abi_major=PIN_THREADS_ABI,.size=sizeof(api),
        .query=query,.create=create,.join=join,.tls_get=get_tls,.yield=checkpoint};
    if(!strcmp(mode,"legacy4")){api.size=offsetof(struct pin_threads_api,gpu_wait);api.abi_minor=4;}
    uint32_t valid_size=api.size;
    assert(!pin_threads_get(0));
    struct pin_boot bad=boot;bad.magic=0;assert(!pin_threads_get(&bad));
    bad=boot;bad.size=offsetof(struct pin_boot,get_abi);assert(!pin_threads_get(&bad));
    bad=boot;bad.get_abi=0;assert(!pin_threads_get(&bad));
    api.size=95;assert(!pin_threads_get(&boot));api.size=valid_size;
    api.abi_major=1;assert(!pin_threads_get(&boot));api.abi_major=PIN_THREADS_ABI;
    int status=pin_main(0,0);
    if(!strcmp(mode,"timeout")||!strcmp(mode,"create-error"))assert(status==1&&!freed);
    else assert(status==0&&freed==(!strcmp(mode,"unsupported")?0u:2u));
    if(created)assert(yields>=157);
    printf("sample mock %s PASS (workers%u, frees%u)\n",mode,created,freed);
    // Simulate whole-program heap retirement after kernel teardown. The error
    // assertions above proved the sample did not reclaim an unjoined stack.
    for(unsigned i=0;i<allocations;i++)if(allocated[i])__real_free(allocated[i]);
}
