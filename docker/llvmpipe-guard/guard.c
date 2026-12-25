// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Preloaded into the test runs that draw with Mesa's software drivers; never shipped (#1634).
//
// llvmpipe's main thread sees a scene finished without taking its fence's mutex (lp_fence_signalled),
// so it can free the fence while the last drawing thread is still releasing that mutex: the thread
// then writes into freed memory, and the program dies later, anywhere. Mesa 23.2.1 to 26.0.0 have it.
// Here the driver's destroy of a mutex waits until its holder has released it.
//
// Only a destroy called by a Mesa driver waits. A held mutex destroyed by any other code is a bug of
// that code and stays as visible as without this library. Nothing is caught: a crash stays a crash.

#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <threads.h>
#include <unistd.h>

static atomic_long waits;
// for scenes.c, which draws until there are some
long llvmpipeGuardWaits(void) { return waits; }

static int calledByMesa(const void* caller) {
    Dl_info info;
    if (!dladdr(caller, &info) || !info.dli_fname) return 0;
    const char* slash = strrchr(info.dli_fname, '/');
    const char* name = slash ? slash + 1 : info.dli_fname;
    // OpenGL up to Mesa 24.1, OpenGL since, Vulkan (lavapipe)
    return !strcmp(name, "swrast_dri.so") || !strncmp(name, "libgallium", 10) || !strcmp(name, "libvulkan_lvp.so");
}

static void waitForHolder(pthread_mutex_t* mutex, const void* caller) {
    if (__atomic_load_n(&mutex->__data.__lock, __ATOMIC_ACQUIRE) == 0) return;
    if (mutex->__data.__owner == gettid() || !calledByMesa(caller)) return;
    pthread_mutex_lock(mutex);
    pthread_mutex_unlock(mutex);
    waits++;
    // (one write, so lines of several processes do not mix)
    dprintf(STDERR_FILENO, "[llvmpipe guard] waited for a mutex the driver was about to free (#1634)\n");
}

int pthread_mutex_destroy(pthread_mutex_t* mutex) {
    static int (*real)(pthread_mutex_t*);
    if (!real) real = (int (*)(pthread_mutex_t*))dlsym(RTLD_NEXT, "pthread_mutex_destroy");
    waitForHolder(mutex, __builtin_return_address(0));
    return real(mutex);
}

// a Mesa built on the C library's threads.h; glibc's mtx_t is a pthread_mutex_t
void mtx_destroy(mtx_t* mutex) {
    static void (*real)(mtx_t*);
    if (!real) real = (void (*)(mtx_t*))dlsym(RTLD_NEXT, "mtx_destroy");
    waitForHolder((pthread_mutex_t*)mutex, __builtin_return_address(0));
    real(mutex);
}
