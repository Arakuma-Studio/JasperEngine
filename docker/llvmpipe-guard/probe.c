// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// check.sh's other preloaded library, loaded after the guard. It holds a drawing thread back between
// the fence's broadcast and the release of its mutex, where the system seldom stops one by itself, and
// counts the mutexes that are destroyed while held. PROBE_OWN=1: the test's own held mutex, which the
// guard must leave alone, is among them.

#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <threads.h>
#include <unistd.h>

static atomic_long destroyed, held;

static void count(pthread_mutex_t* mutex) {
    destroyed++;
    if (__atomic_load_n(&mutex->__data.__lock, __ATOMIC_ACQUIRE) != 0) held++;
}

int pthread_mutex_destroy(pthread_mutex_t* mutex) {
    static int (*real)(pthread_mutex_t*);
    if (!real) real = (int (*)(pthread_mutex_t*))dlsym(RTLD_NEXT, "pthread_mutex_destroy");
    count(mutex);
    return real(mutex);
}

void mtx_destroy(mtx_t* mutex) {
    static void (*real)(mtx_t*);
    if (!real) real = (void (*)(mtx_t*))dlsym(RTLD_NEXT, "mtx_destroy");
    count((pthread_mutex_t*)mutex);
    real(mutex);
}

static void holdBack(void) {
    static __thread int drawing = -1;
    if (drawing < 0) {
        char name[32] = "";
        pthread_getname_np(pthread_self(), name, sizeof name);
        drawing = strncmp(name, "llvmpipe", 8) == 0;
    }
    if (drawing) usleep(300);
}

int pthread_cond_broadcast(pthread_cond_t* condition) {
    static int (*real)(pthread_cond_t*);
    if (!real) real = (int (*)(pthread_cond_t*))dlvsym(RTLD_NEXT, "pthread_cond_broadcast", "GLIBC_2.3.2");
    const int result = real(condition);
    holdBack();
    return result;
}

int cnd_broadcast(cnd_t* condition) {
    static int (*real)(cnd_t*);
    if (!real) real = (int (*)(cnd_t*))dlsym(RTLD_NEXT, "cnd_broadcast");
    const int result = real(condition);
    holdBack();
    return result;
}

// scenes.c prints them as it ends
long probeDestroyed(void) { return destroyed; }
long probeHeld(void) { return held; }
