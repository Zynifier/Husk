/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A masked, skinned mesh drawn as Unreal does, depth alone and then colour where the depth is equal: no pixel is lost ($TL_ANGLE_EGL is needed). */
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
    if (!h) { puts("es31_depth_equal: skipped (no TL_ANGLE_EGL)"); return 0; }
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


    GL(void, glUniform4fv, int, int, const float *); GL(void, glClear, unsigned); GL(void, glEnable, unsigned); GL(void, glDepthFunc, unsigned); GL(void, glDepthMask, unsigned char); GL(void, glColorMask, unsigned char,unsigned char,unsigned char,unsigned char);
    GL(void, glBindVertexBuffer, unsigned, unsigned, long, int); GL(void, glVertexAttribFormat, unsigned, int, unsigned, unsigned, unsigned); GL(void, glVertexAttribIFormat, unsigned, int, unsigned, unsigned);
    GL(void, glVertexAttribBinding, unsigned, unsigned); GL(void, glEnableVertexAttribArray, unsigned); GL(void, glClearColor, float,float,float,float);
    GL(void, glReadPixels, int, int, int, int, unsigned, unsigned, void *); GL(void, glGenRenderbuffers, int, unsigned *); GL(void, glBindRenderbuffer, unsigned, unsigned); GL(void, glRenderbufferStorage, unsigned, unsigned, int, int); GL(void, glFramebufferRenderbuffer, unsigned, unsigned, unsigned, unsigned); GL(void, glDrawArrays, unsigned, int, int);
    enum { W = 256 };
    unsigned rt, fb, rb; glGenTextures(1, &rt); glBindTexture(0x0DE1, rt); glTexStorage2D(0x0DE1, 1, 0x8058, W, W); glGenRenderbuffers(1,&rb); glBindRenderbuffer(0x8D41,rb); glRenderbufferStorage(0x8D41,0x8CAC,W,W);
    glGenFramebuffers(1, &fb); glBindFramebuffer(0x8D40, fb); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, rt, 0); glFramebufferRenderbuffer(0x8D40,0x8D00,0x8D41,rb); glViewport(0, 0, W, W); glBindTexture(0x0DE1, 0);
    const char *head = "#version 310 es\nprecision highp float;\nprecision highp int;\nuniform vec4 vc3_h[225];\nuniform vec4 vp[4];\nuniform vec4 lw[5];\n"
      "layout(location=0) in vec4 a0;\nlayout(location=3) in uvec4 a3;\nlayout(location=4) in vec4 a4;\nlayout(location=2) in vec4 a2;\n%s\n"
      "mat3x4 B(uint i){ int k=int(i)*3; return mat3x4(vc3_h[k],vc3_h[k+1],vc3_h[k+2]); }\n"
      "void main(){ mat3x4 m=B(a3.x)*a4.x; m+=B(a3.y)*a4.y; m+=B(a3.z)*a4.z; m+=B(a3.w)*a4.w; vec3 p=vec4(a0.xyz,1.0)*m;\n"
      " vec4 w; w.xyz=lw[0].xyz*p.xxx+(lw[1].xyz*p.yyy+lw[2].xyz*p.zzz); w.xyz=w.xyz+lw[3].xyz; w.w=1.0; %s\n"
      " vec4 c=vp[0]*w.xxxx+(vp[1]*w.yyyy+(vp[2]*w.zzzz+vp[3]*w.wwww)); gl_Position=c; %s }\n";
    char v1[4000], v2[4000];
    snprintf(v1,4000,head,"","","");
    snprintf(v2,4000,head,"layout(location=0) out vec4 o0;\nlayout(location=1) out vec4 o1;\nlayout(location=2) out vec4 o2;","vec3 n=vec4(a2.xyz,0.0)*m; o0=vec4(n,1.0); o1=w;","o2=c*w.yyyy; o1.w=c.z/c.w;");
    const char *f1="#version 310 es\nprecision highp float;\nvoid main(){}\n", *f2="#version 310 es\nprecision highp float;\nlayout(location=0) in vec4 o0;\nlayout(location=1) in vec4 o1;\nlayout(location=2) in vec4 o2;\nlayout(location=0) out vec4 o;\nvoid main(){ o=vec4(1.0,abs(o0.x)+abs(o1.x)*0.001+abs(o2.x)*0.001,0.0,1.0); }\n";
    unsigned P[2]; const char *vv[2]={v1,v2}, *ff[2]={f1,f2};
    srand(7); float bones[900], vpm[16]={1.31f,.02f,.11f,.11f, .03f,1.29f,.07f,.07f, -.21f,.13f,.0007f,.97f, .05f,-.11f,9.7f,412.3f}, lwm[20]={.83f,.12f,.31f,0,-.17f,.91f,.09f,0,-.28f,-.07f,.88f,0,113.7f,-87.3f,41.9f,0,0,0,0,0};
    for(int i=0;i<900;i++) bones[i]=((i%12)==0||(i%12)==5||(i%12)==10?1.f:0.f)+(rand()%2000-1000)*(i%4==3?.004f:.00009f);
    for (int k=0;k<2;k++){ unsigned a=glCreateShader(0x8B31),b=glCreateShader(0x8B30); int ok=0; P[k]=glCreateProgram(); glShaderSource(a,1,&vv[k],0); glCompileShader(a); glShaderSource(b,1,&ff[k],0); glCompileShader(b); glAttachShader(P[k],a); glAttachShader(P[k],b); glLinkProgram(P[k]); glGetProgramiv(P[k],0x8B82,&ok); assert(ok);
        glUseProgram(P[k]); glUniform4fv(glGetUniformLocation(P[k],"vc3_h"),225,bones); glUniform4fv(glGetUniformLocation(P[k],"vp"),4,vpm); glUniform4fv(glGetUniformLocation(P[k],"lw"),5,lwm); }
    enum { N = 30000 }; typedef struct { float p[3]; unsigned char i[4], w[4]; signed char n[4]; } V; V *vx=calloc(N,sizeof(V));
    for(int t=0;t<N;t+=3){ float cx=rand()%800-400, cy=rand()%800-400, cz=rand()%200-100; for(int j=0;j<3;j++){ V*q=&vx[t+j]; q->p[0]=cx+rand()%60; q->p[1]=cy+rand()%60; q->p[2]=cz+rand()%20; int l=255; for(int b=0;b<4;b++){ q->i[b]=rand()%75; int w=b==3?l:rand()%(l+1); q->w[b]=w; l-=w; } q->n[0]=127; } }
    unsigned vb; glGenBuffers(1,&vb); glBindBuffer(0x8892,vb); glBufferData(0x8892,N*sizeof(V),vx,0x88E4); glBindVertexBuffer(0,vb,0,sizeof(V));
    glVertexAttribFormat(0,3,0x1406,0,0); glVertexAttribIFormat(3,4,0x1401,12); glVertexAttribFormat(4,4,0x1401,1,16); glVertexAttribFormat(2,4,0x1400,1,20);
    int at[]={0,3,4,2}; for(int i=0;i<4;i++){ glVertexAttribBinding(at[i],0); glEnableVertexAttribArray(at[i]); }
    glEnable(0x0B71); glDepthFunc(0x0203); glDepthMask(1); glClearColor(0,0,0,1); glClear(0x4100);
    static unsigned px[W*W], all[W*W];
    glUseProgram(P[1]); glDrawArrays(4,0,N); glReadPixels(0,0,W,W,0x1908,0x1401,all); int want=0; for(int i=0;i<W*W;i++) want+=(all[i]&255)==255;
    glClear(0x4100); glColorMask(0,0,0,0); glUseProgram(P[0]); glDrawArrays(4,0,N); glColorMask(1,1,1,1); glDepthMask(0); glDepthFunc(0x0202); glUseProgram(P[1]); glDrawArrays(4,0,N);
    glReadPixels(0,0,W,W,0x1908,0x1401,px); int got=0; for(int i=0;i<W*W;i++) got+=(px[i]&255)==255;
    printf("covered %d pixels, kept by the depth-equal pass %d (%.1f%%), err 0x%x\n",want,got,100.0*got/(want?want:1),glGetError());
    assert(want > 1000 && got == want);
    puts("es31_depth_equal: ok (drawn on ANGLE)");
    return 0;
}
