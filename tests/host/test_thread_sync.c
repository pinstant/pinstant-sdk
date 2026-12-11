/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <pinstant/pin_thread_sync.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <assert.h>
#include <stdio.h>
static uint64_t now(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
static int wait_word(volatile uint32_t *p, uint32_t expected, uint64_t us) {
    struct timespec ts = {(time_t)(us/1000000), (long)(us%1000000)*1000};
    int r=(int)syscall(SYS_futex, p, FUTEX_WAIT_PRIVATE, expected,
                       us == UINT64_MAX ? NULL : &ts, NULL, 0);
    if (!r) return 0;
    return errno == EAGAIN ? PIN_E_AGAIN : errno == ETIMEDOUT ? PIN_E_TIMEDOUT :
           errno == EINTR ? 0 : PIN_E_IO;
}
static int wake_word(volatile uint32_t *p, uint32_t n) {
    return (int)syscall(SYS_futex,p,FUTEX_WAKE_PRIVATE,n>0x7fffffff ? 0x7fffffff : n,NULL,NULL,0);
}
static const struct pin_threads_api api = {.abi_major=PIN_THREADS_ABI, .abi_minor=1,
    .size=sizeof(api), .clock_us=now, .wait_word=wait_word, .wake_word=wake_word};
static struct pin_thread_mutex mutex;
static struct pin_thread_cond cond;
static unsigned sum, produced, consumed, queue, finished;
static void *increment(void *arg) {
    (void)arg;
    for (unsigned i=0; i<5000; i++) {
        assert(!pin_thread_mutex_lock(&api,&mutex,UINT64_MAX));
        sum++;
        assert(!pin_thread_mutex_unlock(&api,&mutex));
    }
    return NULL;
}
static void *consumer(void *arg) {
    (void)arg;
    for (;;) {
        assert(!pin_thread_mutex_lock(&api,&mutex,UINT64_MAX));
        while (!queue && !finished) assert(!pin_thread_cond_wait(&api,&cond,&mutex,UINT64_MAX));
        if (!queue && finished) { assert(!pin_thread_mutex_unlock(&api,&mutex)); return NULL; }
        queue--; consumed++;
        assert(!pin_thread_mutex_unlock(&api,&mutex));
    }
}
int main(void) {
    pthread_t threads[8];
    for (unsigned i=0; i<8; i++) assert(!pthread_create(&threads[i],NULL,increment,NULL));
    for (unsigned i=0; i<8; i++) pthread_join(threads[i],NULL);
    assert(sum == 40000);
    assert(!pin_thread_mutex_lock(&api,&mutex,0));
    uint64_t start=now();
    assert(pin_thread_mutex_lock(&api,&mutex,1000) == PIN_E_TIMEDOUT && now()-start >= 1000);
    assert(pin_thread_cond_wait(&api,&cond,&mutex,1000) == PIN_E_TIMEDOUT);
    assert(pin_thread_mutex_lock(&api,&mutex,0) == PIN_E_TIMEDOUT); // cond wait reacquired it
    assert(!pin_thread_mutex_unlock(&api,&mutex));
    for (unsigned i=0; i<8; i++) assert(!pthread_create(&threads[i],NULL,consumer,NULL));
    for (unsigned i=0; i<10000; i++) {
        assert(!pin_thread_mutex_lock(&api,&mutex,UINT64_MAX));
        queue++; produced++;
        assert(!pin_thread_cond_signal(&api,&cond,1));
        assert(!pin_thread_mutex_unlock(&api,&mutex));
    }
    assert(!pin_thread_mutex_lock(&api,&mutex,UINT64_MAX));
    finished=1;
    assert(!pin_thread_cond_signal(&api,&cond,UINT32_MAX));
    assert(!pin_thread_mutex_unlock(&api,&mutex));
    for (unsigned i=0; i<8; i++) pthread_join(threads[i],NULL);
    assert(consumed == produced && produced == 10000 && queue == 0);
    cond.sequence = UINT32_MAX-1;
    assert(!pin_thread_cond_signal(&api,&cond,1) && cond.sequence == UINT32_MAX);
    assert(!pin_thread_cond_signal(&api,&cond,1) && cond.sequence == UINT32_MAX);
    assert(!pin_thread_mutex_lock(&api,&mutex,0));
    assert(pin_thread_cond_wait(&api,&cond,&mutex,0) == PIN_E_TIMEDOUT);
    assert(!pin_thread_mutex_unlock(&api,&mutex));
    puts("Thread sync PASS: 8 threads, 40000 protected increments, 10000 condition deliveries, timeout/relock");
}
