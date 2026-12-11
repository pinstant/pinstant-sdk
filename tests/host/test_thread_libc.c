/* SPDX-License-Identifier: MIT
 * Real SDK allocator/errno provider, symbol-prefixed by the runner.
 */
#define _GNU_SOURCE
#include <pinstant/pin_thread_libc.h>
#include <pinstant/pin_abi.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <sched.h>

void pin_libc_heap_init(void *,size_t);
size_t pin_libc_heap_used(void);
void *pin_malloc(size_t), *pin_calloc(size_t,size_t), *pin_realloc(void *,size_t);
void pin_free(void *);
void *pin_aligned_alloc(size_t,size_t);
int pin_posix_memalign(void **,size_t,size_t);
int *pin___errno_location(void);
int pin_pin_thread_libc_init(const struct pin_threads_api *);
int pin_libc_thread_checkpoint_install(void (*)(void));
static _Thread_local int checking;
static unsigned checkpoint_count;
static void allocation_checkpoint(void) {
    if(checking)return;
    checking=1;
    /* A reentrant allocation proves the callback runs after the metadata
     * lock is released, rather than deadlocking under it. */
    int saved=*pin___errno_location();
    void *p=pin_malloc(32);if(p)pin_free(p);
    *pin___errno_location()=saved;
    __atomic_add_fetch(&checkpoint_count,1,__ATOMIC_RELAXED);checking=0;
}
extern int pin_errno;
static unsigned char heap[16*1024*1024] __attribute__((aligned(16)));
void pin___pin_heap_init(void) { pin_libc_heap_init(heap,sizeof(heap)); }
static _Thread_local uint32_t thread_index;
static _Thread_local uint64_t generation;
static uint32_t context_index(void) { return thread_index; }
static uint64_t current(void) { return generation; }
static int query(struct pin_thread_caps *out) {
    *out=(struct pin_thread_caps){sizeof(*out),PIN_THREAD_CONTEXT_INDEX|PIN_THREAD_MULTIPLEXED,16,16,16384};
    return 0;
}
static int wait_word(volatile uint32_t *p,uint32_t value,uint64_t timeout) {
    assert(timeout == UINT64_MAX);
    int r=(int)syscall(SYS_futex,p,FUTEX_WAIT_PRIVATE,value,NULL,NULL,0);
    return r == 0 || errno == EINTR ? 0 : errno == EAGAIN ? PIN_E_AGAIN : PIN_E_IO;
}
static int wake_word(volatile uint32_t *p,uint32_t count) {
    return (int)syscall(SYS_futex,p,FUTEX_WAKE_PRIVATE,count,NULL,NULL,0);
}
static const struct pin_threads_api api={.abi_major=PIN_THREADS_ABI,.abi_minor=2,.size=sizeof(api),
    .query=query,.current=current,.context_index=context_index,.wait_word=wait_word,.wake_word=wake_word};
struct args { uint32_t thread_index; uint64_t generation; };
static void *unhooked_worker(void *arg) {
    uintptr_t tag=(uintptr_t)arg;
    for(unsigned i=0;i<4000;i++) {
        unsigned char *p=pin_malloc(200+tag);assert(p);
        memset(p,(int)tag,200+tag);
        for(unsigned j=0;j<200+tag;j++) assert(p[j] == (unsigned char)tag);
        pin_free(p);
    }
    return NULL;
}
static void *worker(void *arg) {
    const struct args *a=arg;thread_index=a->thread_index;generation=a->generation;
    assert(*pin___errno_location() == 0); // every reused context starts clean
    assert(pin_pin_thread_libc_init(&api) == PIN_E_ACCES);
    int marker=(int)(1000+generation);
    for(unsigned i=0;i<1000;i++) {
        *pin___errno_location()=marker;
        size_t size=17+(i*37+thread_index)%400;
        unsigned char *p=pin_malloc(size);assert(p && !((uintptr_t)p&15));
        memset(p,(int)(thread_index+i),size);
        unsigned char *q=pin_realloc(p,size+900);assert(q);
        for(size_t j=0;j<size;j++) assert(q[j] == (unsigned char)(thread_index+i));
        pin_free(q);
        p=pin_calloc(31,7);assert(p);
        for(unsigned j=0;j<217;j++) assert(!p[j]);
        pin_free(p);
        void *aligned=NULL;assert(!pin_posix_memalign(&aligned,64,97));
        assert(!((uintptr_t)aligned&63));memset(aligned,0x6d,97);
        q=pin_realloc(aligned,800);assert(q);
        for(unsigned j=0;j<97;j++) assert(q[j] == 0x6d);
        pin_free(q);
        aligned=pin_aligned_alloc(256,512);assert(aligned && !((uintptr_t)aligned&255));
        pin_free(aligned);
        sched_yield();
        assert(*pin___errno_location() == marker);
    }
    return NULL;
}
int main(void) {
    pin___pin_heap_init();
    pthread_t baseline[8];
    for(unsigned i=0;i<8;i++) assert(!pthread_create(&baseline[i],NULL,unhooked_worker,(void*)(uintptr_t)(i+1)));
    for(unsigned i=0;i<8;i++) pthread_join(baseline[i],NULL);
    assert(pin_libc_heap_used() == 0);
    assert(!pin_libc_thread_checkpoint_install(allocation_checkpoint));
    pin_errno=1234;
    assert(pin_pin_thread_libc_init(NULL) == PIN_E_NOSYS);
    struct pin_threads_api old=api;old.size=104;
    assert(pin_pin_thread_libc_init(&old) == PIN_E_NOSYS);
    assert(!pin_pin_thread_libc_init(&api));
    assert(!pin_pin_thread_libc_init(&api) && *pin___errno_location() == 1234);
    struct pin_threads_api different=api;
    assert(pin_pin_thread_libc_init(&different) == PIN_E_BUSY);
    assert(pin_pin_thread_libc_init(&old) == PIN_E_NOSYS);
    for(unsigned batch=0;batch<12;batch++) {
        pthread_t threads[8];struct args args[8];
        for(unsigned i=0;i<8;i++) {
            args[i]=(struct args){i+1,1+batch*16+i};
            assert(!pthread_create(&threads[i],NULL,worker,&args[i]));
        }
        for(unsigned i=0;i<8;i++) pthread_join(threads[i],NULL);
        assert(pin_libc_heap_used() == 0 && *pin___errno_location() == 1234);
    }
    assert(!pin_malloc(SIZE_MAX) && *pin___errno_location() == ENOMEM);
    assert(!pin_calloc(SIZE_MAX,2) && *pin___errno_location() == ENOMEM);
    assert(!pin_aligned_alloc(3,12) && *pin___errno_location() == EINVAL);
    *pin___errno_location()=77;void *out=(void*)0x1234;
    assert(pin_posix_memalign(&out,3,64) == EINVAL && out == (void*)0x1234);
    assert(pin_posix_memalign(&out,64,SIZE_MAX) == ENOMEM && out == (void*)0x1234);
    assert(*pin___errno_location() == 77);
    unsigned char *p=pin_malloc(100);assert(p);memset(p,0x53,100);
    assert(!pin_realloc(p,SIZE_MAX) && *pin___errno_location() == ENOMEM);
    for(unsigned i=0;i<100;i++) assert(p[i] == 0x53);
    pin_free(p);assert(pin_libc_heap_used() == 0);
    assert(checkpoint_count>1000);
    p=pin_malloc(sizeof(heap)-32);assert(p); // coalescing recovered the entire arena
    pin_free(p);assert(pin_libc_heap_used() == 0);
    puts("Thread libc PASS: real SDK heap/errno, 128000 allocation cycles, generation reuse, alignment and OOM preservation");
}
