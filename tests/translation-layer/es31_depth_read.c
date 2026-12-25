/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A shader that asks Unreal's way how far the scene behind it is gets that, and again after something nearer is drawn, also when its
 * program comes back from a saved binary ($TL_ANGLE_EGL is needed). */
#include "../../src/translation-layer-next/husk-tl-egl.c"

#include <assert.h>
#include <stdarg.h>
void tl_log_line(const char *f, ...) { va_list a; va_start(a,f); vprintf(f,a); puts(""); va_end(a); }

static void *(*gpa)(const char *);
#define GL(ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))tl_egl_resolve(#name); assert(name)

int main(void)
{
    const char *lib = getenv("TL_ANGLE_EGL");
    void *h = lib ? dlopen(lib, RTLD_NOW) : NULL;
    if (!h) { puts("es31_depth_read: skipped (no TL_ANGLE_EGL)"); return 0; }
    gpa = dlsym(h, "eglGetProcAddress"); a_eglGetProcAddress = (void *)gpa;
#define E_(t, n) t = (void *)(dlsym(h, n) ?: gpa(n))
    void *(*getpd)(unsigned, void *, const int *); E_(getpd, "eglGetPlatformDisplayEXT"); unsigned (*init)(void *, int *, int *); E_(init, "eglInitialize");
    unsigned (*choose)(void *, const int *, void **, int, int *); E_(choose, "eglChooseConfig"); void *(*mk)(void *, void *, void *, const int *); E_(mk, "eglCreateContext");
    unsigned (*cur)(void *, void *, void *, void *); E_(cur, "eglMakeCurrent"); E_(*(void **)&a_eglGetCurrentContext, "eglGetCurrentContext"); E_(*(void **)&a_glGetIntegerv, "glGetIntegerv");
    int da[] = { 0x3203, 0x3489, 0x3038 }, ca[] = { 0x3040, 0x40, 0x3038 }, xa[] = { 0x3098, 3, 0x3038 }, a, b, n; void *cfg, *d = getpd(0x3202, NULL, da);
    tl_egl_es31_shim(true); assert(init(d, &a, &b));
    choose(d, ca, &cfg, 1, &n); void *x = mk(d, cfg, NULL, xa); assert(cur(d, NULL, NULL, x)); E.ready = true;

    GL(void, glGenTextures, int, unsigned *); GL(void, glBindTexture, unsigned, unsigned); GL(void, glTexStorage2D, unsigned, int, unsigned, int, int);
    GL(void, glGenFramebuffers, int, unsigned *); GL(void, glBindFramebuffer, unsigned, unsigned); GL(void, glFramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int);
    GL(void, glGenRenderbuffers, int, unsigned *); GL(void, glBindRenderbuffer, unsigned, unsigned); GL(void, glRenderbufferStorage, unsigned, unsigned, int, int); GL(void, glFramebufferRenderbuffer, unsigned, unsigned, unsigned, unsigned);
    GL(unsigned, glCreateShader, unsigned); GL(void, glShaderSource, unsigned, int, const char *const *, const int *); GL(void, glCompileShader, unsigned);
    GL(unsigned, glCreateProgram, void); GL(void, glAttachShader, unsigned, unsigned); GL(void, glLinkProgram, unsigned); GL(void, glGetProgramiv, unsigned, unsigned, int *);
    GL(void, glUseProgram, unsigned); GL(unsigned, glGetError, void); GL(void, glEnable, unsigned); GL(void, glDisable, unsigned); GL(void, glBlendFunc, unsigned, unsigned); GL(void, glDepthFunc, unsigned);
    GL(void, glViewport, int, int, int, int); GL(void, glClear, unsigned); GL(void, glReadPixels, int, int, int, int, unsigned, unsigned, void *); GL(void, glDrawArrays, unsigned, int, int);
    GL(void, glUniform1f, int, float); GL(int, glGetUniformLocation, unsigned, const char *); GL(void, glDepthMask, unsigned); GL(void, glScissor, int, int, int, int); GL(void, glGetProgramBinary, unsigned, int, int *, unsigned *, void *); GL(void, glProgramBinary, unsigned, unsigned, const void *, int);
    const char *vs = "#version 310 es\nuniform float z;\nvoid main(){ vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*4.0-1.0; gl_Position=vec4(p,z*2.0-1.0,1.0); }\n";
    const char *fs[2] = { "#version 310 es\nprecision highp float;\nlayout(location=0) out vec4 o;\nvoid main(){ o=vec4(0.0,0.0,0.0,1.0); }\n",
        "#version 310 es\n#ifdef GL_ARM_shader_framebuffer_fetch_depth_stencil\n#extension GL_ARM_shader_framebuffer_fetch_depth_stencil : enable\n#endif\nprecision highp float;\nlayout(location=0) out vec4 out_Target0;\n"
        "#ifdef GL_ARM_shader_framebuffer_fetch_depth_stencil\n  float DepthbufferFetchES2() { return gl_LastFragDepthARM; }\n#else\n  float DepthbufferFetchES2() { return 0.0; }\n#endif\n"
        "void main(){ float d=DepthbufferFetchES2(); out_Target0=vec4(d,0.0,0.0,1.0); }\n" };
    unsigned P[3]; int ok = 0;
    for (int k = 0; k < 2; k++) {
        unsigned s1 = glCreateShader(0x8B31), s2 = glCreateShader(0x8B30); P[k] = glCreateProgram();
        glShaderSource(s1, 1, &vs, 0); glCompileShader(s1); glShaderSource(s2, 1, &fs[k], 0); glCompileShader(s2);
        glAttachShader(P[k], s1); glAttachShader(P[k], s2); glLinkProgram(P[k]); glGetProgramiv(P[k], 0x8B82, &ok); assert(ok);
    }
    static char bin[1 << 20]; int len = 0; unsigned bf = 0; glGetProgramBinary(P[1], sizeof(bin), &len, &bf, bin); P[2] = glCreateProgram(); glProgramBinary(P[2], bf, bin, len); glGetProgramiv(P[2], 0x8B82, &ok); assert(ok);
    static const unsigned format[] = { 0x88F0 /* D24S8 */, 0x81A6 /* D24 */, 0x8CAC /* D32F */ };
    for (int f = 0; f < 3; f++) for (int k = 1; k < 3; k++) {
        unsigned rt, fb, rb; glGenTextures(1, &rt); glBindTexture(0x0DE1, rt); glTexStorage2D(0x0DE1, 1, 0x8058, 64, 32); glGenRenderbuffers(1, &rb); glBindRenderbuffer(0x8D41, rb); glRenderbufferStorage(0x8D41, format[f], 64, 32);
        glGenFramebuffers(1, &fb); glBindFramebuffer(0x8D40, fb); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, rt, 0); glFramebufferRenderbuffer(0x8D40, f ? 0x8D00 : 0x821A, 0x8D41, rb); glViewport(0, 0, 64, 32);
        glEnable(0x0B71); glDepthFunc(0x0203); glDepthMask(1); glClear(0x4100);
        float z[2] = { 0.8f, 0.2f };
        for (int i = 0; i < 2; i++) {                                  /* the far wall, then a nearer one over its right half */
            glEnable(0x0C11); glScissor(i * 32, 0, 64, 32); glDepthMask(1); glDepthFunc(0x0203); glUseProgram(P[0]); glUniform1f(glGetUniformLocation(P[0], "z"), z[i]); glDrawArrays(4, 0, 3);
            glScissor(0, 0, 64, 32); glDepthMask(0); glDepthFunc(0x0207); glUseProgram(P[k]); glUniform1f(glGetUniformLocation(P[k], "z"), 0.1f); glDrawArrays(4, 0, 3);
            unsigned l, r; glReadPixels(5, 5, 1, 1, 0x1908, 0x1401, &l); glReadPixels(60, 5, 1, 1, 0x1908, 0x1401, &r);
            assert(!glGetError()); assert(abs((int)(l & 255) - 204) <= 1); assert(abs((int)(r & 255) - (i ? 51 : 204)) <= 1);
        }
        glDisable(0x0C11);
        /* a picture with no depth of its own is told 0 (nothing behind), not what the last one left */
        unsigned bare, px; glGenFramebuffers(1, &bare); glBindFramebuffer(0x8D40, bare); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, rt, 0); glDrawArrays(4, 0, 3);
        glReadPixels(5, 5, 1, 1, 0x1908, 0x1401, &px); assert(!glGetError()); assert((px & 255) == 0);
    }
    puts("es31_depth_read: ok (drawn on ANGLE)");
    return 0;
}
