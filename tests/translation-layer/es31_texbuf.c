/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Buffer textures on a 3.0 context: the shader is rewritten, and (given an ANGLE, $TL_ANGLE_EGL) the texels read are the buffer's. */
#include "../../src/translation-layer-next/husk-tl-egl.c"

#include <assert.h>
void tl_log_line(const char *f, ...) { (void)f; }

static void *(*gpa)(const char *);
#define GL(ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))tl_egl_resolve(#name); assert(name)

static unsigned pixel(void)
{
    GL(void, glReadPixels, int, int, int, int, unsigned, unsigned, void *); GL(void, glDrawArrays, unsigned, int, int);
    unsigned p = 0; glDrawArrays(4, 0, 3); glReadPixels(0, 0, 1, 1, 0x1908, 0x1401, &p); return p;
}

int main(void)
{
    char *s = es31_texbuf_rewrite("#version 300 es\nuniform highp samplerBuffer vs1;\nuniform highp isamplerBuffer vs10;\nuniform highp sampler2D t;\n"
                                  "void main(){ texelFetch(vs1,int(a)); texelFetch( vs10, 3); texelFetch(t,ivec2(0),0); }\n");
    assert(strstr(s, "uniform highp sampler2D vs1;") && strstr(s, "uniform highp isampler2D vs10;"));
    assert(strstr(s, "husk_tb(vs1,int(a)); husk_tb( vs10, 3); texelFetch(t,ivec2(0),0);"));
    assert(strstr(s, "husk_tb(highp usampler2D") < strstr(s, "uniform highp sampler2D vs1"));
    free(s);
    assert(!es31_texbuf_rewrite("#version 300 es\nuniform sampler2D t;\n"));

    const char *lib = getenv("TL_ANGLE_EGL");
    void *h = lib ? dlopen(lib, RTLD_NOW) : NULL;
    if (!h) { puts("es31_texbuf: ok (the rewrite only: no TL_ANGLE_EGL)"); return 0; }
    gpa = dlsym(h, "eglGetProcAddress"); a_eglGetProcAddress = (void *)gpa;
#define E_(t, n) t = (void *)(dlsym(h, n) ?: gpa(n))
    void *(*getpd)(unsigned, void *, const int *); E_(getpd, "eglGetPlatformDisplayEXT"); unsigned (*init)(void *, int *, int *); E_(init, "eglInitialize");
    unsigned (*choose)(void *, const int *, void **, int, int *); E_(choose, "eglChooseConfig"); void *(*mk)(void *, void *, void *, const int *); E_(mk, "eglCreateContext");
    unsigned (*cur)(void *, void *, void *, void *); E_(cur, "eglMakeCurrent"); E_(*(void **)&a_eglGetCurrentContext, "eglGetCurrentContext"); E_(*(void **)&a_glGetIntegerv, "glGetIntegerv");
    int da[] = { 0x3203, 0x3489, 0x3038 }, ca[] = { 0x3040, 0x40, 0x3038 }, xa[] = { 0x3098, 3, 0x3038 }, a, b, n; void *cfg, *d = getpd(0x3202, NULL, da);
    assert(init(d, &a, &b)); choose(d, ca, &cfg, 1, &n); void *x = mk(d, cfg, NULL, xa); assert(cur(d, NULL, NULL, x));
    E.ready = true; tl_egl_es31_shim(true);

    GL(void, glGenTextures, int, unsigned *); GL(void, glBindTexture, unsigned, unsigned); GL(void, glActiveTexture, unsigned); GL(void, glTexStorage2D, unsigned, int, unsigned, int, int);
    GL(void, glGenFramebuffers, int, unsigned *); GL(void, glBindFramebuffer, unsigned, unsigned); GL(void, glFramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int);
    GL(void, glGenBuffers, int, unsigned *); GL(void, glBindBuffer, unsigned, unsigned); GL(void, glBufferData, unsigned, long, const void *, unsigned);
    GL(void, glBufferSubData, unsigned, long, long, const void *); GL(void *, glMapBufferRange, unsigned, long, long, unsigned); GL(unsigned char, glUnmapBuffer, unsigned);
    GL(void, glTexBufferEXT, unsigned, unsigned, unsigned); GL(void, glTexBufferRangeEXT, unsigned, unsigned, unsigned, long, long);
    GL(void, glGenSamplers, int, unsigned *); GL(void, glBindSampler, unsigned, unsigned); GL(void, glSamplerParameteri, unsigned, unsigned, int);
    GL(unsigned, glCreateShader, unsigned); GL(void, glShaderSource, unsigned, int, const char *const *, const int *); GL(void, glCompileShader, unsigned);
    GL(unsigned, glCreateProgram, void); GL(void, glAttachShader, unsigned, unsigned); GL(void, glLinkProgram, unsigned); GL(void, glGetProgramiv, unsigned, unsigned, int *);
    GL(void, glUseProgram, unsigned); GL(int, glGetUniformLocation, unsigned, const char *); GL(void, glUniform1i, int, int); GL(unsigned, glGetError, void);
    GL(void, glViewport, int, int, int, int); GL(void, glPixelStorei, unsigned, int); GL(void, glGetIntegerv, unsigned, int *);

    unsigned rt, fb; glGenTextures(1, &rt); glBindTexture(0x0DE1, rt); glTexStorage2D(0x0DE1, 1, 0x8058, 1, 1);
    glGenFramebuffers(1, &fb); glBindFramebuffer(0x8D40, fb); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, rt, 0); glViewport(0, 0, 1, 1); glBindTexture(0x0DE1, 0);

    const char *vs = "#version 310 es\nvoid main(){ gl_Position = vec4(gl_VertexID==1?3.0:-1.0, gl_VertexID==2?3.0:-1.0, 0.0, 1.0); }\n";
    const char *fs = "#version 310 es\nprecision highp float;\n#ifdef GL_EXT_texture_buffer\n#extension GL_EXT_texture_buffer : enable\n#endif\nuniform highp samplerBuffer f;\nuniform highp isamplerBuffer k;\n"
                     "uniform int at;\nlayout(location=0) out vec4 o;\nvoid main(){ o = vec4(texelFetch(f,int(at)).x, float(texelFetch(k,at).x), 0.0, 255.0) / 255.0; }\n";
    unsigned v_ = glCreateShader(0x8B31), f_ = glCreateShader(0x8B30), p = glCreateProgram(); int ok = 0;
    glShaderSource(v_, 1, &vs, NULL); glCompileShader(v_); glShaderSource(f_, 1, &fs, NULL); glCompileShader(f_);
    glAttachShader(p, v_); glAttachShader(p, f_); glLinkProgram(p); glGetProgramiv(p, 0x8B82, &ok); assert(ok);
    glUseProgram(p); glUniform1i(glGetUniformLocation(p, "f"), 2); glUniform1i(glGetUniformLocation(p, "k"), 3); int at = glGetUniformLocation(p, "at");

    enum { N = 10000 };                                     /* three rows, the last one short */
    float *f = malloc(N * 4); int *k = malloc(N * 4); for (int i = 0; i < N; i++) { f[i] = (float)(i % 251); k[i] = i % 241; }
    unsigned buf[2], tex[2], smp; glGenBuffers(2, buf); glGenTextures(2, tex); glGenSamplers(1, &smp);
    glSamplerParameteri(smp, 0x2801, 0x2601); glSamplerParameteri(smp, 0x2800, 0x2601);   /* linear: the textures would be incomplete */
    glBindBuffer(0x8892, buf[0]); glBufferData(0x8892, N * 4, f, 0x88E8); glBindBuffer(0x8892, buf[1]); glBufferData(0x8892, N * 4, k, 0x88E8);
    glActiveTexture(0x84C2); glBindTexture(0x8C2A, tex[0]); glTexBufferEXT(0x8C2A, 0x822E, buf[0]);
    glActiveTexture(0x84C3); glBindTexture(0x8C2A, tex[1]); glTexBufferEXT(0x8C2A, 0x8235, buf[1]);
    glBindSampler(2, smp); glBindSampler(3, smp); glPixelStorei(0x0CF2, 7);
    int where[] = { 0, 1, 4095, 4096, 8191, 8192, N - 1 };
#define SEES(i, x, y) (glUniform1i(at, i), pixel() == (0xFF000000u | (unsigned)(y) << 8 | (unsigned)(x)))
    for (int i = 0; i < 7; i++) assert(SEES(where[i], where[i] % 251, where[i] % 241));
    float nine = 9; glBindBuffer(0x8892, buf[0]); glBufferSubData(0x8892, 4096 * 4, 4, &nine); assert(SEES(4096, 9, 4096 % 241));           /* written after use */
    int *m = glMapBufferRange(0x8892, 0, 4, 2); assert(m); memcpy(m, &nine, 4); glUnmapBuffer(0x8892); assert(SEES(0, 9, 0));
    glBufferData(0x8892, 40, f, 0x88E8); assert(SEES(5, 5, 5));                                                                              /* smaller */
    glActiveTexture(0x84C2); glBindTexture(0x8C2A, tex[0]); glBindBuffer(0x8892, buf[0]); glBufferData(0x8892, N * 4, f, 0x88E8);
    glTexBufferRangeEXT(0x8C2A, 0x822E, buf[0], 1024, 400); assert(SEES(3, 256 + 3 - 251, 3));
    int row = 0, now = 0; glGetIntegerv(0x0CF2, &row); glGetIntegerv(0x84E0, &now); assert(row == 7 && now == 0x84C2);                      /* the game's state is as it was */
    glBindTexture(0x8C2A, 0); glGetIntegerv(0x8919 /* GL_SAMPLER_BINDING */, &now); assert(now == (int)smp);

    const char *cs = "#version 310 es\nlayout(local_size_x=1) in;\nvoid main(){}\n"; unsigned c_ = glCreateShader(0x91B9), cp = glCreateProgram();
    glShaderSource(c_, 1, &cs, NULL); glCompileShader(c_); glAttachShader(cp, c_); glLinkProgram(cp); ok = 0; glGetProgramiv(cp, 0x8B82, &ok); assert(ok);
    int align = 0; glGetIntegerv(0x919F, &align); assert(align == 16);                                                                       /* 0 puts every particle system in one place */
    tl_egl_gpu_name("Adreno (TM) 640"); GL(const char *, glGetString, unsigned); assert(!strcmp(glGetString(0x1F01), "Adreno (TM) 640"));
    assert(glGetError() == 0);
    puts("es31_texbuf: ok (drawn on ANGLE)");
    return 0;
}
