/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * glCopyImageSubData, which ANGLE's Metal back end lacks. Unreal looks for it to decide whether to stream at all: without it every
 * texture and mesh stays at the detail it was loaded with, and a character whose wanted level never arrives is not drawn. Nothing in
 * ES 3.0 copies compressed texels between textures, so the Metal textures behind the GL ones are noted as ANGLE makes them
 * (glTexStorage makes them at once) and copied on ANGLE's own queue, where Metal keeps the order of commands and tracks the hazards.
 */
#include <objc/message.h>
#include <objc/runtime.h>
void *objc_autoreleasePoolPush(void); void objc_autoreleasePoolPop(void *); void *MTLCreateSystemDefaultDevice(void);

typedef struct { unsigned long v[3]; } cp_size3;                      /* MTLOrigin, MTLSize */
/* shortcut: one table of names for every context, fine while a game shares its contexts; key it by share group when one does not */
static struct { pthread_mutex_t mu; void *queue; Method texture, queue_m; IMP new_texture, new_queue; struct cp_tex { unsigned name; void *tex; struct cp_tex *next; } *tab[4096]; }
    g_copy = { .mu = PTHREAD_MUTEX_INITIALIZER };
static __thread struct { bool on; void *tex; } t_copy;                /* the texture ANGLE makes while this thread is in glTexStorage */

static void *cp_send(void *o, const char *sel) { return ((void *(*)(void *, SEL))objc_msgSend)(o, sel_registerName(sel)); }
#include "husk-tl-egl-async.inc"
static void *cp_new_texture(void *dev, SEL sel, void *desc)
{
    void *t = ((void *(*)(void *, SEL, void *))g_copy.new_texture)(dev, sel, desc);
    if (t_copy.on && t && !t_copy.tex) t_copy.tex = cp_send(t, "retain");
    return t;
}
static void *cp_new_queue(void *dev, SEL sel)
{
    void *q = ((void *(*)(void *, SEL))g_copy.new_queue)(dev, sel);
    if (t_copy.on && q && !g_copy.queue) g_copy.queue = cp_send(q, "retain");
    return q;
}
/* around ANGLE's start: notes the queue it makes */
static void copy_starting(bool on)
{
    pthread_mutex_lock(&g_copy.mu);
    void *dev;
    if (on && !g_copy.new_texture && (dev = MTLCreateSystemDefaultDevice())) {
        Class c = object_getClass((id)dev);
        g_copy.texture = class_getInstanceMethod(c, sel_registerName("newTextureWithDescriptor:"));
        g_copy.queue_m = class_getInstanceMethod(c, sel_registerName("newCommandQueue"));
        if (g_copy.texture && g_copy.queue_m) {
            g_copy.new_texture = method_getImplementation(g_copy.texture); g_copy.new_queue = method_getImplementation(g_copy.queue_m);
            method_setImplementation(g_copy.texture, (IMP)cp_new_texture); method_setImplementation(g_copy.queue_m, (IMP)cp_new_queue);
        }
        if (g_es31_shim) as_install(c);
        cp_send(dev, "release");
    }
    t_copy.on = on;
    pthread_mutex_unlock(&g_copy.mu);
}

static struct cp_tex **cp_slot(unsigned name)
{
    struct cp_tex **p = &g_copy.tab[name & 4095];
    while (*p && (*p)->name != name) p = &(*p)->next;
    return p;
}
static void cp_set(unsigned name, void *tex)                          /* takes over the reference; NULL forgets the texture */
{
    pthread_mutex_lock(&g_copy.mu);
    struct cp_tex **p = cp_slot(name), *e = *p;
    void *old = e ? e->tex : NULL;
    if (e && !tex) { *p = e->next; free(e); }
    else if (e) e->tex = tex;
    else if (tex && (e = malloc(sizeof(*e)))) { *e = (struct cp_tex){ name, tex, NULL }; *p = e; }
    else old = tex;
    pthread_mutex_unlock(&g_copy.mu);
    if (old) cp_send(old, "release");
}
static void *cp_get(unsigned name)
{
    pthread_mutex_lock(&g_copy.mu);
    struct cp_tex *e = *cp_slot(name); void *t = e ? cp_send(e->tex, "retain") : NULL;
    pthread_mutex_unlock(&g_copy.mu);
    return t;
}
static void cp_stored(unsigned target)
{
    void *tex = t_copy.tex; t_copy.tex = NULL; t_copy.on = false;
    int name = 0;
    a_glGetIntegerv(target == 0x0DE1 ? 0x8069 : target == 0x8513 ? 0x8514 : target == 0x8C1A ? 0x8C1D : target == 0x806F ? 0x806A : 0x900A, &name);
    if (tex && name) cp_set((unsigned)name, tex); else if (tex) cp_send(tex, "release");
}
static void (*r_glTexStorage2D)(unsigned, int, unsigned, int, int);
static void w_glTexStorage2D(unsigned t, int n, unsigned f, int w, int h) { t_copy.on = true; r_glTexStorage2D(t, n, f, w, h); cp_stored(t); }
static void (*r_glTexStorage3D)(unsigned, int, unsigned, int, int, int);
static void w_glTexStorage3D(unsigned t, int n, unsigned f, int w, int h, int d) { t_copy.on = true; r_glTexStorage3D(t, n, f, w, h, d); cp_stored(t); }
static void (*r_glDeleteTextures)(int, const unsigned *);
static void w_glDeleteTextures(int n, const unsigned *names) { for (int i = 0; names && i < n; i++) cp_set(names[i], NULL); r_glDeleteTextures(n, names); }

static void copy_image(unsigned sn, unsigned st, int sl, int sx, int sy, int sz, unsigned dn, unsigned dt, int dl, int dx, int dy, int dz, int w, int h, int d)
{
    if (w <= 0 || h <= 0 || d <= 0) return;
    void *s = cp_get(sn), *t = cp_get(dn);
    if (s && t && cp_send(s, "pixelFormat") == cp_send(t, "pixelFormat")) {
        static void (*flush)(void); if (!flush) flush = (void (*)(void))a_eglGetProcAddress("glFlush");
        flush();                                                      /* what ANGLE has recorded so far goes to the queue first */
        void *pool = objc_autoreleasePoolPush(), *cb = cp_send(g_copy.queue, "commandBuffer"), *enc = cp_send(cb, "blitCommandEncoder");
        bool sv = st == 0x806F, dv = dt == 0x806F;                    /* a volume has depth, everything else has slices */
        for (int i = 0; i < d; i++)
            ((void (*)(void *, SEL, void *, unsigned long, unsigned long, cp_size3, cp_size3, void *, unsigned long, unsigned long, cp_size3))objc_msgSend)(enc,
                sel_registerName("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:"),
                s, sv ? 0 : sz + i, sl, (cp_size3){ { sx, sy, sv ? sz + i : 0 } }, (cp_size3){ { w, h, 1 } }, t, dv ? 0 : dz + i, dl, (cp_size3){ { dx, dy, dv ? dz + i : 0 } });
        cp_send(enc, "endEncoding"); cp_send(cb, "commit");
        objc_autoreleasePoolPop(pool);
    } else {
        /* shortcut: only textures made with glTexStorage are known, note glTexImage ones too when a game copies those */
        static atomic_int said; if (atomic_fetch_add(&said, 1) < 8) tl_log_line("gl: glCopyImageSubData %u (%x) to %u (%x): %s", sn, st, dn, dt, s && t ? "different formats" : "not made with glTexStorage");
    }
    if (s) cp_send(s, "release");
    if (t) cp_send(t, "release");
}
