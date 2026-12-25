/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A skinned mesh as Unreal draws one, its unused bone inputs given each way a game may: always there ($TL_ANGLE_EGL is needed to draw). */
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
    if (!h) { puts("es31_skin: skipped (no TL_ANGLE_EGL)"); return 0; }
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


    const char *vs = "#version 310 es\nuniform highp vec4 vc3_h[225];\nuniform highp vec4 pad_h[50];\n"
      "layout(location=0) in highp vec4 a0;\nlayout(location=3) in highp uvec4 a3;\nlayout(location=4) in highp vec4 a4;\nlayout(location=11) in highp vec3 a11;\nlayout(location=12) in highp vec3 a12;\n"
      "layout(location=14) in highp uvec4 a14;\nlayout(location=15) in highp vec4 a15;\nlayout(location=0) out highp vec4 c;\n"
      "vec3 b(uint i, vec4 p){ int k=int(i)*3; return vec3(dot(vc3_h[k],p),dot(vc3_h[k+1],p),dot(vc3_h[k+2],p)); }\n"
      "void main(){ vec4 p=vec4(a0.xyz,1.0); vec3 q=b(a3.x,p)*a4.x+b(a3.y,p)*a4.y+b(a3.z,p)*a4.z+b(a3.w,p)*a4.w+b(a14.x,p)*a15.x+b(a14.y,p)*a15.y+b(a14.z,p)*a15.z+b(a14.w,p)*a15.w; "
      "q+=(a11+a12)*pad_h[49].x; gl_Position=vec4(q.xy,0.0,1.0); c=pad_h[48]; }\n";
    const char *fs = "#version 310 es\nprecision highp float;\nlayout(location=0) in highp vec4 c;\nlayout(location=0) out vec4 o;\nvoid main(){ o=c; }\n";
    unsigned v_ = glCreateShader(0x8B31), f_ = glCreateShader(0x8B30), p = glCreateProgram(); int ok = 0;
    glShaderSource(v_, 1, &vs, NULL); glCompileShader(v_); glShaderSource(f_, 1, &fs, NULL); glCompileShader(f_);
    glAttachShader(p, v_); glAttachShader(p, f_); glLinkProgram(p); glGetProgramiv(p, 0x8B82, &ok); assert(ok); glUseProgram(p);
    GL(void, glUniform4fv, int, int, const float *); GL(void, glClear, unsigned); GL(void, glClearColor, float,float,float,float);
    GL(void, glBindVertexBuffer, unsigned, unsigned, long, int); GL(void, glVertexAttribFormat, unsigned, int, unsigned, unsigned, unsigned); GL(void, glVertexAttribIFormat, unsigned, int, unsigned, unsigned);
    GL(void, glVertexAttribBinding, unsigned, unsigned); GL(void, glEnableVertexAttribArray, unsigned); GL(void, glDisableVertexAttribArray, unsigned);
    GL(void, glDrawElements, unsigned, int, unsigned, const void *); GL(void, glReadPixels, int, int, int, int, unsigned, unsigned, void *);
    float bones[225*4]={0}; for(int i=0;i<75;i++) for(int r=0;r<3;r++) bones[(i*3+r)*4+r]=1;
    float pad_[50*4]={0}; pad_[48*4+1]=1; pad_[48*4+3]=1;
    glUniform4fv(glGetUniformLocation(p,"vc3_h[0]")>=0?glGetUniformLocation(p,"vc3_h[0]"):glGetUniformLocation(p,"vc3_h"),225,bones); glUniform4fv(glGetUniformLocation(p,"pad_h"),50,pad_);
    struct { float pos[3]; unsigned char idx[4], w[4]; } vtx[3]={{{-1,-1,0},{1,2,3,74},{255,0,0,0}},{{3,-1,0},{1,2,3,74},{255,0,0,0}},{{-1,3,0},{1,2,3,74},{255,0,0,0}}};
    unsigned short ix[3]={0,1,2}; unsigned vb[4]; glGenBuffers(4,vb);
    glBindBuffer(0x8892,vb[0]); glBufferData(0x8892,sizeof vtx,vtx,0x88E4);
    unsigned zero4=0; glBindBuffer(0x8892,vb[1]); glBufferData(0x8892,4,&zero4,0x88E4);
    unsigned char z64[64]={0}; glBindBuffer(0x8892,vb[3]); glBufferData(0x8892,64,z64,0x88E4);
    glBindBuffer(0x8893,vb[2]); glBufferData(0x8893,6,ix,0x88E4);
    glClearColor(0,0,0,1);
    for (int cs=0; cs<10; cs++) {
        static const char *nm[]={"all real, no placeholders (attribs off)","placeholder int format, 64B, stride 0","placeholder int format, 4B, stride 0","placeholder COLOR format on 14, 64B","placeholder COLOR format on 14, 4B","14 on, no buffer","11/12 on, no buffer","float3 on 4B buffer","buffer 0 bound after real","int 14 fed SHORT4"};
        for (unsigned a=0;a<16;a++) glDisableVertexAttribArray(a);
        glBindVertexBuffer(0,vb[0],0,sizeof vtx[0]); for (unsigned a=1;a<16;a++) glBindVertexBuffer(a,0,0,0);
        glVertexAttribFormat(0,3,0x1406,0,0); glVertexAttribBinding(0,0); glEnableVertexAttribArray(0);
        glVertexAttribIFormat(3,4,0x1401,12); glVertexAttribBinding(3,0); glEnableVertexAttribArray(3);
        glVertexAttribFormat(4,4,0x1401,1,16); glVertexAttribBinding(4,0); glEnableVertexAttribArray(4);
        unsigned nb = cs==2||cs==4||cs==7 ? vb[1] : vb[3];
        #define ON(at,bind) (glVertexAttribBinding(at,bind), glEnableVertexAttribArray(at))
        if (cs) {
            glVertexAttribFormat(11,3,0x1406,0,0); glVertexAttribFormat(12,3,0x1406,0,0); glVertexAttribFormat(15,4,0x1401,1,0);
            if (cs==3||cs==4) glVertexAttribFormat(14,4,0x1401,1,0); else if (cs==9) glVertexAttribIFormat(14,4,0x1403,0); else glVertexAttribIFormat(14,4,0x1401,0);
            glBindVertexBuffer(1,cs==5?0:nb,0,0); glBindVertexBuffer(2,cs==6?0:nb,0,0); glBindVertexBuffer(3,nb,0,0);
            if (cs==8) { glBindVertexBuffer(1,0,0,0); }
            ON(14,1); ON(15,3); if (cs>=6||cs==1) { ON(11,2); ON(12,2); }
        }
        while (glGetError()) {}
        glClear(0x4000); glDrawElements(4,3,0x1403,NULL); unsigned e=glGetError(), px=0; glReadPixels(0,0,1,1,0x1908,0x1401,&px); unsigned e2=glGetError();
        printf("%-45s %s  draw err 0x%x read err 0x%x\n",nm[cs],px==0xFF00FF00u?"DRAWN":"INVISIBLE",e,e2);
        assert(px == 0xFF00FF00u && !e);
    }
    puts("es31_skin: ok (drawn on ANGLE)");
    return 0;
}
