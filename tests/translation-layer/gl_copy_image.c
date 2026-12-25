/* SPDX-License-Identifier: GPL-2.0-or-later */
/* glCopyImageSubData over an ANGLE without it ($TL_ANGLE_EGL): compressed levels move between textures, in order with the draws around them. */
#include "../../src/translation-layer-next/husk-tl-egl.c"

#include <assert.h>
void tl_log_line(const char *f, ...) { (void)f; }
#define GL(ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))tl_egl_resolve(#name); assert(name)

static void block(uint8_t *b, unsigned r, unsigned g) { uint16_t c[4] = { r * 257, g * 257, 0, 0xffff }; memcpy(b, "\xfc\xfd\xff\xff\xff\xff\xff\xff", 8); memcpy(b + 8, c, 8); }   /* ASTC, one colour */

int main(void)
{
    const char *lib = getenv("TL_ANGLE_EGL");
    void *h = lib ? dlopen(lib, RTLD_NOW) : NULL;
    if (!h) { puts("gl_copy_image: skipped (no TL_ANGLE_EGL)"); return 0; }
    a_eglGetProcAddress = dlsym(h, "eglGetProcAddress");
#define E_(t, n) *(void **)&t = (void *)(dlsym(h, n) ?: a_eglGetProcAddress(n))
    void *(*getpd)(unsigned, void *, const int *); E_(getpd, "eglGetPlatformDisplayEXT"); E_(a_eglInitialize, "eglInitialize"); E_(a_glGetIntegerv, "glGetIntegerv");
    unsigned (*choose)(void *, const int *, void **, int, int *); E_(choose, "eglChooseConfig"); void *(*mk)(void *, void *, void *, const int *); E_(mk, "eglCreateContext");
    unsigned (*cur)(void *, void *, void *, void *); E_(cur, "eglMakeCurrent");
    int da[] = { 0x3203, 0x3489, 0x3038 }, ca[] = { 0x3040, 0x40, 0x3038 }, xa[] = { 0x3098, 3, 0x3038 }, a, b, n; void *cfg, *d = getpd(0x3202, NULL, da);
    assert(w_eglInitialize(d, &a, &b)); choose(d, ca, &cfg, 1, &n); void *x = mk(d, cfg, NULL, xa); assert(cur(d, NULL, NULL, x)); E.ready = true;

    GL(const char *, glGetString, unsigned); assert(strstr(glGetString(0x1F03), " GL_EXT_copy_image"));          /* Unreal streams nothing unless it is there */
    GL(void, glCopyImageSubData, unsigned, unsigned, int, int, int, int, unsigned, unsigned, long, long, long, long, long, long, long);     /* the guest's stack slots */
    GL(void, glGenTextures, int, unsigned *); GL(void, glBindTexture, unsigned, unsigned); GL(void, glTexStorage2D, unsigned, int, unsigned, int, int); GL(void, glDeleteTextures, int, const unsigned *);
    GL(void, glCompressedTexSubImage2D, unsigned, int, int, int, int, int, unsigned, int, const void *); GL(void, glGenFramebuffers, int, unsigned *); GL(void, glBindFramebuffer, unsigned, unsigned);
    GL(void, glFramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int); GL(void, glViewport, int, int, int, int); GL(void, glClearColor, float, float, float, float); GL(void, glClear, unsigned);
    GL(unsigned, glCreateShader, unsigned); GL(void, glShaderSource, unsigned, int, const char *const *, const int *); GL(void, glCompileShader, unsigned); GL(unsigned, glCreateProgram, void);
    GL(void, glAttachShader, unsigned, unsigned); GL(void, glLinkProgram, unsigned); GL(void, glUseProgram, unsigned); GL(int, glGetUniformLocation, unsigned, const char *); GL(void, glUniform1i, int, int);
    GL(void, glDrawArrays, unsigned, int, int); GL(void, glReadPixels, int, int, int, int, unsigned, unsigned, void *); GL(unsigned, glGetError, void);

    unsigned t[4], fb; glGenTextures(4, t); glGenFramebuffers(1, &fb); uint8_t data[64];
    for (int i = 0; i < 4; i++) block(data + 16 * i, i == 3 ? 255 : 0, i == 3 ? 0 : 255);                          /* green, its last block red */
    glBindTexture(0x0DE1, t[0]); glTexStorage2D(0x0DE1, 3, 0x93B0, 16, 16); glCompressedTexSubImage2D(0x0DE1, 1, 0, 0, 8, 8, 0x93B0, 64, data);
    glBindTexture(0x0DE1, t[1]); glTexStorage2D(0x0DE1, 2, 0x93B0, 8, 8);
    glCopyImageSubData(t[0], 0x0DE1, 1, 0, 0, 0, t[1], 0x0DE1, 0, 0, 0, 0, 8, 8, 1);
    glCopyImageSubData(t[0], 0x0DE1, 1, 4, 4, 0, t[1], 0x0DE1, 1, 0, 0, 0, 4, 4, 1);
    glDeleteTextures(1, t); assert(!cp_get(t[0]));

    for (int i = 2; i < 4; i++) { glBindTexture(0x0DE1, t[i]); glTexStorage2D(0x0DE1, 1, 0x8058, 1, 1); }
    glBindFramebuffer(0x8D40, fb); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, t[2], 0); glViewport(0, 0, 1, 1);
    const char *vs = "#version 300 es\nvoid main(){ gl_Position = vec4(gl_VertexID==1?3.0:-1.0, gl_VertexID==2?3.0:-1.0, 0.0, 1.0); }\n";
    const char *fs = "#version 300 es\nprecision highp float;\nuniform sampler2D s; uniform int at, l;\nout vec4 o;\nvoid main(){ o = texelFetch(s, ivec2(at), l); }\n";
    unsigned v = glCreateShader(0x8B31), f = glCreateShader(0x8B30), p = glCreateProgram(); glShaderSource(v, 1, &vs, NULL); glCompileShader(v); glShaderSource(f, 1, &fs, NULL); glCompileShader(f);
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p); glUseProgram(p); glBindTexture(0x0DE1, t[1]);
    unsigned px;
#define AT(i, lev) (glUniform1i(glGetUniformLocation(p, "at"), i), glUniform1i(glGetUniformLocation(p, "l"), lev), glDrawArrays(4, 0, 3), glReadPixels(0, 0, 1, 1, 0x1908, 0x1401, &px), px)
    assert(AT(0, 0) == 0xFF00FF00u && AT(7, 0) == 0xFF0000FFu && AT(0, 1) == 0xFF0000FFu);                         /* a whole level, and one block of it */
    glClearColor(0, 0, 1, 1); glClear(0x4000);                                                                     /* not flushed: the copy still comes after it, and before the next */
    glCopyImageSubData(t[2], 0x0DE1, 0, 0, 0, 0, t[3], 0x0DE1, 0, 0, 0, 0, 1, 1, 1);
    glClearColor(1, 1, 1, 1); glClear(0x4000); glBindTexture(0x0DE1, t[3]); assert(AT(0, 0) == 0xFFFF0000u);         /* read by drawing it: ANGLE's own read of a texture it never wrote uses a CPU copy on a Mac */
    glCopyImageSubData(t[3], 0x0DE1, 0, 0, 0, 0, t[1], 0x0DE1, 0, 0, 0, 0, 1, 1, 1);                               /* formats that do not match: nothing happens */
    glCopyImageSubData(999, 0x0DE1, 0, 0, 0, 0, t[1], 0x0DE1, 0, 0, 0, 0, 1, 1, 1);
    assert(glGetError() == 0);
    puts("gl_copy_image: ok (drawn on ANGLE)");
    return 0;
}
