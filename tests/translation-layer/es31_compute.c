/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Unreal's automatic exposure without compute: fill, sum the brightness, work out the exposure; the buffers hold what the processor gets ($TL_ANGLE_EGL is needed). */
#include "../../src/translation-layer-next/husk-tl-egl.c"

#include <assert.h>
#include <math.h>
#include <stdarg.h>
void tl_log_line(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); puts(""); va_end(a); }

static void *(*gpa)(const char *);
#define GL(ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))tl_egl_resolve(#name); assert(name)

int main(void)
{
    const char *H = "#version 310 es\nprecision highp float;\nprecision highp int;\n";
    char fill[2000], sum[2000], out[2000];
    snprintf(fill, 2000, "%s%s", H, "layout( local_size_x = 64, local_size_y = 1, local_size_z = 1 ) in;\nuniform uvec4 cu_u[3];\nuniform writeonly layout(r32ui,binding=0) highp uimageBuffer ci0;\n"
             "void main()\n{\n\tuint x = gl_GlobalInvocationID.x+cu_u[1].x;\n\tif (x<cu_u[2].x)\n\t{\n\t\timageStore( ci0, int(x), uvec4(cu_u[0].x));\n\t}\n}\n");
    snprintf(sum, 2000, "%s%s", H, "layout( local_size_x = 16, local_size_y = 8, local_size_z = 1 ) in;\nshared vec2 SharedLuminance[128];\nvoid main() { imageAtomicAdd(ci0, 0, 1u); }\n");
    snprintf(out, 2000, "%s%s", H, "layout( local_size_x = 1, local_size_y = 1, local_size_z = 1 ) in;\nuniform vec4 cu_h[2];\nuniform writeonly layout(rgba32f,binding=0) highp imageBuffer ci0;\n"
             "uniform highp usamplerBuffer cs0;\nuniform highp samplerBuffer cs1;\nvoid main()\n{\n\tfloat w = float(texelFetch(cs0,1).x);\n"
             "\timageStore( ci0, int(0), vec4(float(texelFetch(cs0,0).x)/w, w, texelFetch(cs1,0).x + cu_h[1].x, cu_h[0].y));\n}\n");
    char *t = es31_compute(fill); assert(t && strstr(t, "husk_cs") && !strstr(t, "local_size") && !strstr(t, "imageStore")); free(t);
    t = es31_compute(sum); assert(t && strstr(t, "husk_rows")); free(t); t = es31_compute(out); assert(t); free(t);
    const char *H2 = "#version 310 es\nprecision highp float;\nprecision highp int;\n"; char flat[1000], deep[1000], sky[2500];
    snprintf(flat, 1000, "%s%s", H2, "layout( local_size_x = 8, local_size_y = 8, local_size_z = 1 ) in;\nuniform vec4 cu_h[1];\nuniform writeonly layout(rgba32f,binding=0) highp image2D ci0;\nuniform highp sampler2D cs0;\n"
             "void main()\n{\n\tvec2 p = (vec2(gl_GlobalInvocationID.xy)+vec2(0.5));\n\tif (p.x > 90.0) { imageStore( ci0, ivec2(p), vec4(-1.0)); }\n\telse { imageStore( ci0, ivec2(p), vec4(p, textureLod(cs0, vec2(0.0), 0.0).x, cu_h[0].x)); }\n}\n");
    snprintf(deep, 1000, "%s%s", H2, "layout( local_size_x = 4, local_size_y = 4, local_size_z = 4 ) in;\nuniform writeonly layout(rgba32f,binding=0) highp image3D ci0;\nvoid main()\n{\n\timageStore( ci0, ivec3(ivec3(gl_GlobalInvocationID)), vec4(vec3(gl_GlobalInvocationID), 1.0));\n}\n");
    snprintf(sky, 2500, "%s%s", H2, "layout( local_size_x = 8, local_size_y = 8, local_size_z = 1 ) in;\nuniform vec4 cu_h[1];\nshared vec3 GroupSkyLuminanceSamples[64];\nuniform writeonly layout(rgba32f,binding=0) highp image2D ci0;\n"
             "void main()\n{\n\tint i10;\n\ti10 = int(((gl_GlobalInvocationID.y*8u)+gl_GlobalInvocationID.x));\n\tvec2 v11;\n\tv11.xy = (vec2(gl_GlobalInvocationID.xy)+vec2(5.000000e-01,5.000000e-01));\n"
             "\tGroupSkyLuminanceSamples[i10].xyz = (vec3(v11,float(i10))*cu_h[0].x);\n\tmemoryBarrierShared();\n\tbarrier();\n\tif ((i10<32))\n\t{\n\t\tGroupSkyLuminanceSamples[i10].xyz = (GroupSkyLuminanceSamples[i10]+GroupSkyLuminanceSamples[(i10+32)]);\n\t}\n"
             "\tif ((i10<1))\n\t{\n\t\timageStore( ci0, ivec2(v11), (vec3(1.562500e-02,1.562500e-02,1.562500e-02)*(GroupSkyLuminanceSamples[i10]+GroupSkyLuminanceSamples[(i10+1)])).xyzx);\n\t}\n}\n");
    t = es31_compute_pixels(sky); assert(t && !strstr(t, "shared ") && !strstr(t, "arrier") && !es31_compute(sky)); free(t);
    t = es31_compute_pixels(flat); assert(t && !es31_compute(flat) && !strstr(t, "imageStore") && !strstr(t, "husk_z")); free(t); t = es31_compute_pixels(deep); assert(t && strstr(t, "husk_z")); free(t);
    assert(!es31_compute_pixels(fill) && !es31_compute_pixels(sum) && !es31_compute_pixels(out));
    assert(!es31_compute("#version 310 es\nlayout( local_size_x = 8, local_size_y = 8, local_size_z = 1 ) in;\nuniform image2D i;\nvoid main() { imageStore(i, ivec2(0), vec4(1.0)); }\n"));

    const char *lib = getenv("TL_ANGLE_EGL");
    void *h = lib ? dlopen(lib, RTLD_NOW) : NULL;
    if (!h) { puts("es31_compute: ok (the rewrite only: no TL_ANGLE_EGL)"); return 0; }
    gpa = dlsym(h, "eglGetProcAddress"); a_eglGetProcAddress = (void *)gpa;
#define E_(t, n) t = (void *)(dlsym(h, n) ?: gpa(n))
    void *(*getpd)(unsigned, void *, const int *); E_(getpd, "eglGetPlatformDisplayEXT"); unsigned (*init)(void *, int *, int *); E_(init, "eglInitialize");
    unsigned (*choose)(void *, const int *, void **, int, int *); E_(choose, "eglChooseConfig"); void *(*mk)(void *, void *, void *, const int *); E_(mk, "eglCreateContext");
    unsigned (*cur)(void *, void *, void *, void *); E_(cur, "eglMakeCurrent"); E_(*(void **)&a_eglGetCurrentContext, "eglGetCurrentContext"); E_(*(void **)&a_glGetIntegerv, "glGetIntegerv");
    int da[] = { 0x3203, 0x3489, 0x3038 }, ca[] = { 0x3040, 0x40, 0x3038 }, xa[] = { 0x3098, 3, 0x3038 }, a, b, n; void *cfg, *d = getpd(0x3202, NULL, da);
    assert(init(d, &a, &b)); choose(d, ca, &cfg, 1, &n); void *x = mk(d, cfg, NULL, xa); assert(cur(d, NULL, NULL, x));
    E.ready = true; tl_egl_es31_shim(true);

    GL(void, glGenTextures, int, unsigned *); GL(void, glBindTexture, unsigned, unsigned); GL(void, glActiveTexture, unsigned); GL(void, glTexParameteri, unsigned, unsigned, int);
    GL(void, glTexImage2D, unsigned, int, int, int, int, int, unsigned, unsigned, const void *); GL(void, glTexBuffer, unsigned, unsigned, unsigned);
    GL(void, glGenBuffers, int, unsigned *); GL(void, glBindBuffer, unsigned, unsigned); GL(void, glBufferData, unsigned, long, const void *, unsigned); GL(void *, glMapBufferRange, unsigned, long, long, unsigned); GL(unsigned char, glUnmapBuffer, unsigned);
    GL(unsigned, glCreateShader, unsigned); GL(void, glShaderSource, unsigned, int, const char *const *, const int *); GL(void, glCompileShader, unsigned); GL(unsigned, glCreateProgram, void);
    GL(void, glAttachShader, unsigned, unsigned); GL(void, glLinkProgram, unsigned); GL(void, glGetProgramiv, unsigned, unsigned, int *); GL(void, glUseProgram, unsigned); GL(int, glGetUniformLocation, unsigned, const char *);
    GL(void, glUniform1i, int, int); GL(void, glUniform4fv, int, int, const float *); GL(void, glUniform4uiv, int, int, const unsigned *);
    GL(void, glBindImageTexture, unsigned, unsigned, int, unsigned char, int, unsigned, unsigned); GL(void, glDispatchCompute, unsigned, unsigned, unsigned);
    GL(void, glGenQueries, int, unsigned *); GL(unsigned, glGetError, void); GL(unsigned char, glIsEnabled, unsigned);

    unsigned P[3]; const char *txt[3] = { fill, sum, out };
    for (int i = 0; i < 3; i++) {
        unsigned sh = glCreateShader(0x91B9); P[i] = glCreateProgram(); glShaderSource(sh, 1, &txt[i], NULL); glCompileShader(sh); glAttachShader(P[i], sh); glLinkProgram(P[i]);
        int ok = 0; glGetProgramiv(P[i], 0x8B82, &ok); assert(ok);
        assert(glGetUniformLocation(P[i], "ci0") >= 0);     /* Unreal gives the program its image only if it has this */
    }
    enum { W = 390, HH = 180 };                             /* a quarter of the phone's picture */
    static float lum[W * HH], wt[W * HH]; double sl = 0, sw = 0;
    for (int i = 0; i < W * HH; i++) { lum[i] = (float)(rand() % 1000) / 1000; wt[i] = (float)(rand() % 1000) / 1000; }
    for (int y = 1; y < HH + 1; y += 2) for (int x = 1; x < W + 1; x += 2) {   /* the texel at the corner sampled, clamped as nearest does */
        int k = (y < HH ? y : HH - 1) * W + (x < W ? x : W - 1); double q = fmax(wt[k], .05); sl += lum[k] * q; sw += q;
    }
    unsigned tex[4], buf[2]; glGenTextures(4, tex); glGenBuffers(2, buf);
    for (int i = 0; i < 2; i++) {
        glActiveTexture(0x84C0 + i); glBindTexture(0x0DE1, tex[i]); glTexImage2D(0x0DE1, 0, 0x822E, W, HH, 0, 0x1903, 0x1406, i ? wt : lum);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600); glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F);
    }
    unsigned junk[3] = { 7, 7, 7 }; float old[8] = { 5, 6, 7, 8, 9, 9, 9, 9 };
    glBindBuffer(0x8892, buf[0]); glBufferData(0x8892, 12, junk, 0x88E8); glBindBuffer(0x8892, buf[1]); glBufferData(0x8892, 32, old, 0x88E8);
    glActiveTexture(0x84C2); glBindTexture(0x8C2A, tex[2]); glTexBuffer(0x8C2A, 0x8236, buf[0]); glActiveTexture(0x84C3); glBindTexture(0x8C2A, tex[3]); glTexBuffer(0x8C2A, 0x8814, buf[1]);
#define SEE(b, T, name) glBindBuffer(0x8892, buf[b]); T *name = glMapBufferRange(0x8892, 0, b ? 32 : 12, 1); assert(name)
    for (int frame = 0; frame < 3; frame++) {
        unsigned cu[12] = { 40, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0 };
        glUseProgram(P[0]); glUniform4uiv(glGetUniformLocation(P[0], "cu_u"), 3, cu); glBindImageTexture(0, tex[2], 0, 0, 0, 0x88B9, 0x8236); glDispatchCompute(1, 1, 1);
        { SEE(0, unsigned, u); assert(u[0] == 40 && u[1] == 40 && u[2] == 7); glUnmapBuffer(0x8892); }                    /* no further than it was told */
        float h[4] = { W, HH, 1.f / W, 1.f / HH };
        glUseProgram(P[1]); glUniform4fv(glGetUniformLocation(P[1], "cu_h"), 1, h); glUniform1i(glGetUniformLocation(P[1], "cs0"), 0); glUniform1i(glGetUniformLocation(P[1], "cs1"), 1);
        glDispatchCompute(7, 6, 1);
        double k = 4.0 / W / HH * 1e5, e0 = sl * k, e1 = sw * k;
        { SEE(0, unsigned, u); printf("brightness %u of %.0f, weight %u of %.0f\n", u[0], e0, u[1], e1); assert(fabs(u[0] - e0) < e0 * .005 && fabs(u[1] - e1) < e1 * .005 && u[2] == 7); glUnmapBuffer(0x8892); }
        float o[8] = { 0, 3.5f, 0, 0, 10.f + frame, 0, 0, 0 };
        glUseProgram(P[2]); glUniform4fv(glGetUniformLocation(P[2], "cu_h"), 2, o); glUniform1i(glGetUniformLocation(P[2], "cs0"), 2); glUniform1i(glGetUniformLocation(P[2], "cs1"), 3);
        glBindImageTexture(0, tex[3], 0, 0, 0, 0x88B9, 0x8814); glDispatchCompute(1, 1, 1);
        /* it reads the buffer it writes (last frame's exposure): each frame must see the one before */
        SEE(1, float, f); static double was = 5; assert(fabs(f[0] - e0 / e1) < .01 && fabs(f[2] - was - 10 - frame) < 1e-3 && f[3] == 3.5f && f[4] == 9); was = f[0]; glUnmapBuffer(0x8892);
        assert(!glIsEnabled(0x8C89) && !glGetError());
    }
    GL(void, glTexStorage2D, unsigned, int, unsigned, int, int); GL(void, glTexStorage3D, unsigned, int, unsigned, int, int, int); GL(void, glGenFramebuffers, int, unsigned *); GL(void, glBindFramebuffer, unsigned, unsigned);
    GL(void, glFramebufferTexture2D, unsigned, unsigned, unsigned, unsigned, int); GL(void, glFramebufferTextureLayer, unsigned, unsigned, unsigned, int, int); GL(void, glReadPixels, int, int, int, int, unsigned, unsigned, void *);
    GL(void, glEnable, unsigned); GL(void, glScissor, int, int, int, int); GL(void, glViewport, int, int, int, int); GL(void, glColorMask, unsigned char, unsigned char, unsigned char, unsigned char);
    unsigned pic[3], fb, PP[3]; const char *ptxt[3] = { flat, deep, sky }; static float px[96 * 50 * 4];
    for (int i = 0; i < 3; i++) { unsigned sh = glCreateShader(0x91B9); PP[i] = glCreateProgram(); glShaderSource(sh, 1, &ptxt[i], NULL); glCompileShader(sh); glAttachShader(PP[i], sh); glLinkProgram(PP[i]); int ok = 0; glGetProgramiv(PP[i], 0x8B82, &ok); assert(ok); }
    glGenTextures(3, pic); glActiveTexture(0x84C4); glBindTexture(0x0DE1, pic[2]); glTexStorage2D(0x0DE1, 1, 0x8814, 2, 1); glBindTexture(0x0DE1, pic[0]); glTexStorage2D(0x0DE1, 1, 0x881A, 96, 50); glBindTexture(0x806F, pic[1]); glTexStorage3D(0x806F, 1, 0x881A, 32, 32, 4);
    glEnable(0x0C11); glScissor(3, 3, 1, 1); glEnable(0x0BE2); glEnable(0x0B44); glColorMask(0, 1, 0, 1); glViewport(5, 6, 7, 8);
    float c0[4] = { 9 }; glUseProgram(PP[0]); glUniform4fv(glGetUniformLocation(PP[0], "cu_h"), 1, c0); glUniform1i(glGetUniformLocation(PP[0], "cs0"), 0); glBindImageTexture(0, pic[0], 0, 0, 0, 0x88B9, 0x8814); glDispatchCompute(12, 7, 1);
    glUseProgram(PP[1]); glBindImageTexture(0, pic[1], 0, 1, 0, 0x88B9, 0x8814); glDispatchCompute(8, 8, 1);
    float two[4] = { 2 }; glUseProgram(PP[2]); glUniform4fv(glGetUniformLocation(PP[2], "cu_h"), 1, two); assert(glGetUniformLocation(PP[2], "ci0") >= 0); glBindImageTexture(0, pic[2], 0, 0, 0, 0x88B9, 0x8814); glDispatchCompute(1, 1, 1);
    int vp[4], cm[4]; a_glGetIntegerv(0x0BA2, vp); a_glGetIntegerv(0x0C23, cm); assert(vp[0] == 5 && vp[3] == 8 && !cm[0] && cm[1] && glIsEnabled(0x0C11) && glIsEnabled(0x0BE2) && glIsEnabled(0x0B44));
    glGenFramebuffers(1, &fb); glBindFramebuffer(0x8D40, fb); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, pic[0], 0); glReadPixels(0, 0, 96, 50, 0x1908, 0x1406, px);
    for (int y = 0; y < 50; y++) for (int x = 0; x < 96; x++) { float *q = px + (y * 96 + x) * 4; if (x >= 90) assert(q[0] == -1); else assert(q[0] == x + .5f && q[1] == y + .5f && fabsf(q[2] - lum[0]) < 1e-3 && q[3] == 9); }
    for (int l = 0; l < 4; l++) { glFramebufferTextureLayer(0x8D40, 0x8CE0, pic[1], 0, l); glReadPixels(0, 0, 32, 32, 0x1908, 0x1406, px); for (int i = 0; i < 1024; i++) assert(px[i * 4] == i % 32 && px[i * 4 + 1] == i / 32 && px[i * 4 + 2] == l); }
    glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, pic[2], 0); glReadPixels(0, 0, 2, 1, 0x1908, 0x1406, px);
    if (px[0] != 8 || px[1] != 8 || px[2] != 63 || px[3] != 8 || px[4] || px[6]) { printf("sky light %g %g %g %g, beside it %g\n", px[0], px[1], px[2], px[3], px[6]); return 1; }   /* twice the means of 0.5..7.5 and 0..63 */
    assert(!glGetError());
    puts("es31_compute: ok (run on ANGLE)");
    return 0;
}
