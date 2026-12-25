// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// install.sh's program: draws into two targets in turn, which gives llvmpipe a scene, and so a fence,
// for each draw. scenes <seconds> [held | waited | own]: "held" stops at the first mutex destroyed while
// held (probe.c), "waited" once the guard has waited some times; "own" also destroys a mutex another of
// its threads holds.

#define _GNU_SOURCE
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static GLuint compile(GLenum stage, const char* source) {
    const GLuint shader = glCreateShader(stage);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    return shader;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static pthread_mutex_t own = PTHREAD_MUTEX_INITIALIZER;
static void* holdOwn(void* unused) {
    pthread_mutex_lock(&own);
    pause();
    return unused;
}

// a counter of the preloaded libraries, -1 without its library
static long counter(const char* name) {
    long (*read)(void) = (long (*)(void))dlsym(RTLD_DEFAULT, name);
    return read ? read() : -1;
}

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? atof(argv[1]) : 5;
    const char* mode = argc > 2 ? argv[2] : "";
    const int untilHeld = !strcmp(mode, "held"), untilWaited = !strcmp(mode, "waited");
    PFNEGLGETPLATFORMDISPLAYEXTPROC getDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay display = getDisplay ? getDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : EGL_NO_DISPLAY;
    const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_NONE};
    if (!eglInitialize(display, NULL, NULL) || !eglBindAPI(EGL_OPENGL_API)) return puts("no EGL display"), 2;
    EGLContext context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, version);
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) return puts("no OpenGL 3.3 context"), 2;
    printf("%s, OpenGL %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));

    const GLuint program = glCreateProgram();
    glAttachShader(program, compile(GL_VERTEX_SHADER,
        "#version 330\nvoid main() { gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 4.0 - 1.0, 0.0, 1.0); }"));
    glAttachShader(program, compile(GL_FRAGMENT_SHADER,
        "#version 330\nout vec4 color; void main() { color = vec4(fract(gl_FragCoord.xy * 0.1), 0.0, 1.0); }"));
    glLinkProgram(program);
    glUseProgram(program);
    GLuint vertices, textures[2], targets[2];
    glGenVertexArrays(1, &vertices);
    glBindVertexArray(vertices);
    glGenTextures(2, textures);
    glGenFramebuffers(2, targets);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glBindFramebuffer(GL_FRAMEBUFFER, targets[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[i], 0);
    }
    glViewport(0, 0, 256, 256);

    // allocations of a program beside the driver's: they notice a damaged heap
    void* blocks[256] = {0};
    long scenes = 0;
    for (const double end = now() + seconds; now() < end; scenes++) {
        glBindFramebuffer(GL_FRAMEBUFFER, targets[scenes & 1]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glFlush();
        // pauses: with none the main thread is always ahead, and then waits with the fence's mutex
        usleep(rand() % 1500);
        const int i = rand() % 256;
        free(blocks[i]);
        blocks[i] = malloc(64 + rand() % 2048);
        if ((untilHeld && counter("probeHeld") > 0) || (untilWaited && counter("llvmpipeGuardWaits") >= 20)) break;
    }
    glFinish();

    if (!strcmp(mode, "own")) {
        pthread_t holder;
        pthread_create(&holder, NULL, holdOwn, NULL);
        while (pthread_mutex_trylock(&own) == 0) {
            pthread_mutex_unlock(&own);
            usleep(1000);
        }
        pthread_mutex_destroy(&own);
        puts("own mutex destroyed while held");
    }
    printf("scenes=%ld destroyed=%ld held=%ld\n", scenes, counter("probeDestroyed"), counter("probeHeld"));
    // (the holder of `own` never ends)
    fflush(stdout);
    _exit(0);
}
