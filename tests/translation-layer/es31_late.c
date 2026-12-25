/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A see-through draw whose shaders Metal has never seen holds nothing up: it is left out, spoils no other draw, and comes as soon as
 * it is built. A solid one is there at once ($TL_ANGLE_EGL is needed). */
#include "../../src/translation-layer-next/husk-tl-egl.c"

#include <assert.h>
#include <stdarg.h>
void tl_log_line(const char *f, ...) { va_list a; va_start(a,f); vprintf(f,a); puts(""); va_end(a); }

static void *(*gpa)(const char *);
#define GL(ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))tl_egl_resolve(#name); assert(name)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

int main(void)
{
    const char *lib = getenv("TL_ANGLE_EGL");
    void *h = lib ? dlopen(lib, RTLD_NOW) : NULL;
    if (!h) { puts("es31_late: skipped (no TL_ANGLE_EGL)"); return 0; }
    gpa = dlsym(h, "eglGetProcAddress"); a_eglGetProcAddress = (void *)gpa;
#define E_(t, n) t = (void *)(dlsym(h, n) ?: gpa(n))
    void *(*getpd)(unsigned, void *, const int *); E_(getpd, "eglGetPlatformDisplayEXT"); unsigned (*init)(void *, int *, int *); E_(init, "eglInitialize");
    unsigned (*choose)(void *, const int *, void **, int, int *); E_(choose, "eglChooseConfig"); void *(*mk)(void *, void *, void *, const int *); E_(mk, "eglCreateContext");
    unsigned (*cur)(void *, void *, void *, void *); E_(cur, "eglMakeCurrent"); E_(*(void **)&a_eglGetCurrentContext, "eglGetCurrentContext"); E_(*(void **)&a_glGetIntegerv, "glGetIntegerv");
    int da[] = { 0x3203, 0x3489, 0x3038 }, ca[] = { 0x3040, 0x40, 0x3038 }, xa[] = { 0x3098, 3, 0x3038 }, a, b, n; void *cfg, *d = getpd(0x3202, NULL, da);
    tl_egl_es31_shim(true); copy_starting(true); assert(init(d, &a, &b)); copy_starting(false); assert(g_as.library);
    choose(d, ca, &cfg, 1, &n); void *x = mk(d, cfg, NULL, xa); assert(cur(d, NULL, NULL, x)); E.ready = true;

    GL(void, glGenTextures, int, unsigned *); GL(void, glBindTexture, unsigned, unsigned); GL(void, glTexStorage2D, unsigned, int, unsigned, int, int);
    GL(void, glGenFramebuffers, int, unsigned *); GL(void, glBindFramebuffer, unsigned, unsigned); GL(void, glFramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int);
    GL(void, glGenRenderbuffers, int, unsigned *); GL(void, glBindRenderbuffer, unsigned, unsigned); GL(void, glRenderbufferStorage, unsigned, unsigned, int, int); GL(void, glFramebufferRenderbuffer, unsigned, unsigned, unsigned, unsigned);
    GL(unsigned, glCreateShader, unsigned); GL(void, glShaderSource, unsigned, int, const char *const *, const int *); GL(void, glCompileShader, unsigned);
    GL(unsigned, glCreateProgram, void); GL(void, glAttachShader, unsigned, unsigned); GL(void, glLinkProgram, unsigned); GL(void, glGetProgramiv, unsigned, unsigned, int *);
    GL(void, glUseProgram, unsigned); GL(unsigned, glGetError, void); GL(void, glEnable, unsigned); GL(void, glDisable, unsigned); GL(void, glBlendFunc, unsigned, unsigned); GL(void, glDepthFunc, unsigned);
    GL(void, glViewport, int, int, int, int); GL(void, glClear, unsigned); GL(void, glReadPixels, int, int, int, int, unsigned, unsigned, void *); GL(void, glDrawArrays, unsigned, int, int);
    unsigned rt, fb, rb; glGenTextures(1, &rt); glBindTexture(0x0DE1, rt); glTexStorage2D(0x0DE1, 1, 0x8058, 8, 8); glGenRenderbuffers(1, &rb); glBindRenderbuffer(0x8D41, rb); glRenderbufferStorage(0x8D41, 0x81A6, 8, 8);
    glGenFramebuffers(1, &fb); glBindFramebuffer(0x8D40, fb); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, rt, 0); glFramebufferRenderbuffer(0x8D40, 0x8D00, 0x8D41, rb); glViewport(0, 0, 8, 8);
    glEnable(0x0B71); glDepthFunc(0x0203);

    unsigned P[3]; const char *colour[3] = { "0.0,1.0,0.0,1.0", "1.0,0.0,0.0,1.0", "1.0,0.0,0.0,1.0" };      /* solid green, added red, a light one */
    for (int k = 0; k < 3; k++) {
        char vs[400], fs[6000]; int o, ok = 0;
        /* no two runs share a source, so nothing comes out of Metal's own cache; the work is there to take it a while */
        snprintf(vs, sizeof(vs), "#version 310 es\nvoid main(){ vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*4.0-1.0; gl_Position=vec4(p,float(%d)*1e-30,1.0); }\n", (int)(arc4random() >> 4));
        o = snprintf(fs, sizeof(fs), "#version 310 es\nprecision highp float;\nlayout(location=0) out vec4 o;\nvoid main(){ vec4 c=gl_FragCoord*%d.0;\n", (int)(arc4random() >> 4));
        for (int i = 0; i < (k < 2 ? 100 : 1); i++) o += snprintf(fs + o, sizeof(fs) - o, "c=sin(c.yzwx*%d.5)+cos(c);\n", i);
        snprintf(fs + o, sizeof(fs) - o, "o=vec4(%s)+c*1e-9; }\n", colour[k]);
        const char *v = vs, *f = fs; unsigned s1 = glCreateShader(0x8B31), s2 = glCreateShader(0x8B30); P[k] = glCreateProgram();
        glShaderSource(s1, 1, &v, 0); glCompileShader(s1); glShaderSource(s2, 1, &f, 0); glCompileShader(s2);
        glAttachShader(P[k], s1); glAttachShader(P[k], s2); glLinkProgram(P[k]); glGetProgramiv(P[k], 0x8B82, &ok); assert(ok);
    }
    unsigned px; int frames = 0; double worst = 0, solid = 0, start = now();
    for (;; frames++) {
        glClear(0x4100);
        double t = now(); glDisable(0x0BE2); glUseProgram(P[0]); glDrawArrays(4, 0, 3); if (!frames) solid = now() - t;
        t = now(); glEnable(0x0BE2); glBlendFunc(1, 1); glUseProgram(P[1]); glDrawArrays(4, 0, 3); glDrawArrays(4, 0, 3); if (now() - t > worst) worst = now() - t;
        glReadPixels(4, 4, 1, 1, 0x1908, 0x1401, &px); assert(!glGetError());
        assert((px & 0xffffff) == 0x00ff00 || (px & 0xffffff) == 0x00ffff);               /* green alone, then red added; the first draw never missing */
        if ((px & 0xffffff) == 0x00ffff) break;
        assert(now() - start < 20000);
        usleep(1000);
    }
    printf("solid draw waited %.0f ms; see-through one %d frames late (%.0f ms), held a frame up %.1f ms at most\n", solid, frames, now() - start, worst);
    assert(frames > 0);
    glReadPixels(4, 4, 1, 1, 0x1908, 0x1401, &px); assert(!glGetError());
    /* More kinds of see-through draw than ANGLE keeps pipelines for, as in a match: once built, none may be missing again (the sea came and went) */
    GL(void, glColorMask, unsigned char, unsigned char, unsigned char, unsigned char); GL(void, glBlendEquation, unsigned);
    static const unsigned to[] = { 0, 1, 0x300, 0x301, 0x302, 0x303, 0x304, 0x305, 0x306, 0x307 }, eq[] = { 0x8006, 0x800A, 0x8008 };
    int missing = 1, rounds = 0; glUseProgram(P[2]);
    for (; missing && rounds < 40; rounds++, usleep(250000)) {
        missing = 0;
        for (int k = 0; k < 240; k++) {
            glDisable(0x0BE2); glColorMask(1, 1, 1, 1); glClear(0x4100); glEnable(0x0BE2);
            glColorMask(1, k & 1, k >> 1 & 1, k >> 2 & 1); glBlendFunc(1, to[k / 8 % 10]); glBlendEquation(eq[k / 80]);
            glDrawArrays(4, 0, 3); glReadPixels(4, 4, 1, 1, 0x1908, 0x1401, &px); assert(!glGetError());
            if ((px & 0xff) != 0xff) missing++;
        }
    }
    printf("%d of 240 kinds missing after %d rounds\n", missing, rounds); assert(!missing);
    puts("es31_late: ok (drawn on ANGLE)");
    return 0;
}
