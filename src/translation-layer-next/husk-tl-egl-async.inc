/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Shaders and pipelines Metal builds beside the game. ANGLE has them built inside the link and the first draw that need them, and the
 * game stands still meanwhile: a tenth of a second and more for each new effect. Here the library, its functions and the pipeline are
 * built on other threads. A draw that finds one missing is refused by ANGLE and either waits (es31_late says which) or, when it is a
 * see-through one in the scene (Unreal's particles), is left out until its pipeline is there, a few frames later.
 * ANGLE keeps few pipelines and a match uses more, so it asks for the same ones again and again: they are kept here, or a draw would be
 * late each time (the sea and the clouds came and went).
 */
#include <dispatch/dispatch.h>

#define AS_KEEP 1024                                                  /* shortcut: searched one by one, last used first; hash buckets if a scene needs more */
typedef struct { dispatch_once_t once; atomic_int refs; atomic_bool done; enum { AS_LIBRARY, AS_FUNCTION, AS_PIPELINE } kind; void *owner, *a, *b, *result, *error, *hash; void *next; } as_job;
static struct { pthread_mutex_t mu; as_job *jobs; Class library; Ivar job; IMP new_library, new_pipeline; dispatch_queue_t q[4]; void *late; } g_as = { .mu = PTHREAD_MUTEX_INITIALIZER };

static void as_run(void *p)
{
    as_job *j = p; void *e = NULL, *pool = objc_autoreleasePoolPush();
    if (j->kind == AS_LIBRARY) j->result = ((void *(*)(void *, SEL, void *, void *, void **))g_as.new_library)(j->owner, sel_registerName("newLibraryWithSource:options:error:"), j->a, j->b, &e);
    else if (j->kind == AS_FUNCTION) j->result = ((void *(*)(void *, SEL, void *, void *, void **))objc_msgSend)(j->owner, sel_registerName("newFunctionWithName:constantValues:error:"), j->a, j->b, &e);
    else j->result = ((void *(*)(void *, SEL, void *, void **))g_as.new_pipeline)(j->owner, sel_registerName("newRenderPipelineStateWithDescriptor:error:"), j->a, &e);
    if (!j->result) { static atomic_int said; if (atomic_fetch_add(&said, 1) < 8) tl_log_line("gl: Metal refused a %s: %.300s", j->kind == AS_LIBRARY ? "library" : j->kind == AS_FUNCTION ? "function" : "pipeline", e ? (const char *)cp_send(cp_send(e, "localizedDescription"), "UTF8String") : "no reason given"); }
    j->error = j->result || !e ? NULL : cp_send(e, "retain");
    atomic_store(&j->done, true);
    objc_autoreleasePoolPop(pool);
}
static void as_drop(as_job *j)
{
    if (atomic_fetch_sub(&j->refs, 1) != 1) return;
    void *o[] = { j->owner, j->a, j->b, j->result, j->error };
    for (int i = 0; i < 5; i++) if (o[i]) cp_send(o[i], "release");
    free(j);
}
static void as_wait(as_job *j) { dispatch_once_f(&j->once, j, as_run); }  /* built by whoever comes first, so nobody waits behind the queue */
static void as_background(void *p)
{
    as_job *j = p; void *pool = objc_autoreleasePoolPush();
    as_wait(j); as_drop(j);
    objc_autoreleasePoolPop(pool);
}
/* takes over a, retains the others; one reference is the caller's */
static as_job *as_start(int kind, void *owner, void *a, void *b)
{
    static atomic_uint n; as_job *j = calloc(1, sizeof(*j));
    if (!j) abort();
    j->kind = kind; j->owner = cp_send(owner, "retain"); j->a = a; j->b = b ? cp_send(b, "retain") : NULL; atomic_store(&j->refs, 2);
    dispatch_async_f(g_as.q[atomic_fetch_add(&n, 1) & 3], j, as_background);
    return j;
}

static as_job *as_library_job(void *self) { return (as_job *)object_getIvar((id)self, g_as.job); }
static void *as_library(void *self) { as_job *j = as_library_job(self); as_wait(j); return j->result; }

static bool as_same(void *x, void *y) { return ((bool (*)(void *, SEL, void *))objc_msgSend)(x, sel_registerName("isEqual:"), y); }
/* The function or pipeline asked for: from a job for the same thing, or built now where the caller waits anyway. */
static void *as_get(int kind, void *owner, void *a, void *b, void **err)
{
    void *hash = cp_send(a, "hash"); int n = 0;
    pthread_mutex_lock(&g_as.mu);
    as_job **p = &g_as.jobs, **last = p, *j;
    for (; (j = *p); last = p, p = (as_job **)&j->next, n++)
        if (j->kind == kind && j->owner == owner && j->hash == hash && as_same(j->a, a) && (j->b == b || (b && j->b && as_same(j->b, b)))) break;
    if (j) *p = j->next;
    else {
        if (n >= AS_KEEP) { as_job *old = *last; *last = NULL; as_drop(old); }
        j = as_start(kind, owner, cp_send(a, "copy"), b); j->hash = hash;
    }
    bool late = t_late >= 0 && !atomic_load(&j->done);
    if (late || kind == AS_PIPELINE) { atomic_fetch_add(&j->refs, 1); j->next = g_as.jobs; g_as.jobs = j; }      /* ANGLE keeps the functions it is given */
    pthread_mutex_unlock(&g_as.mu);
    void *r = NULL;
    if (late) { t_late = 1; if (err) *err = g_as.late; }
    else {
        as_wait(j);
        r = j->result ? cp_send(j->result, "retain") : NULL;
        if (err && !r) *err = j->error ? cp_send(cp_send(j->error, "retain"), "autorelease") : g_as.late;
    }
    as_drop(j);
    return r;
}

/* What ANGLE gets for a library: it is there at once, and whoever asks it for anything waits for the real one. */
static void *asl_function(void *self, SEL sel, void *name, void *constants, void **err)
{
    (void)sel; as_job *j = as_library_job(self);
    if (atomic_load(&j->done) && !j->result) { if (err) *err = j->error ? j->error : g_as.late; return NULL; }
    if (t_late >= 0 && !atomic_load(&j->done)) { t_late = 1; if (err) *err = g_as.late; return NULL; }
    void *lib = as_library(self);
    if (!lib) { if (err) *err = j->error ? j->error : g_as.late; return NULL; }
    return as_get(AS_FUNCTION, lib, name, constants, err);
}
static void *asl_forward(void *self, SEL sel, SEL wanted) { (void)sel; (void)wanted; return as_library(self); }
static void asl_dealloc(void *self, SEL sel)
{
    as_drop(as_library_job(self));
    struct objc_super s = { (id)self, class_getSuperclass(g_as.library) };
    ((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&s, sel);
}
static void *as_new_library(void *dev, SEL sel, void *source, void *options, void **err)
{
    (void)sel; (void)err;
    void *l = class_createInstance(g_as.library, 0);
    object_setIvar((id)l, g_as.job, (id)as_start(AS_LIBRARY, dev, cp_send(source, "copy"), options));
    return l;
}
static void *as_new_pipeline(void *dev, SEL sel, void *desc, void **err) { (void)sel; return as_get(AS_PIPELINE, dev, desc, NULL, err); }

static void as_install(Class device)
{
    Method l = class_getInstanceMethod(device, sel_registerName("newLibraryWithSource:options:error:")), p = class_getInstanceMethod(device, sel_registerName("newRenderPipelineStateWithDescriptor:error:"));
    Class c = l && p ? objc_allocateClassPair(objc_getClass("NSObject"), "HuskMetalLibrary", 0) : NULL;
    if (!c) return;
    class_addIvar(c, "job", sizeof(void *), 3, "^v");
    class_addMethod(c, sel_registerName("newFunctionWithName:constantValues:error:"), (IMP)asl_function, "@@:@@^@");
    class_addMethod(c, sel_registerName("forwardingTargetForSelector:"), (IMP)asl_forward, "@@::");
    class_addMethod(c, sel_registerName("dealloc"), (IMP)asl_dealloc, "v@:");
    objc_registerClassPair(c);
    g_as.library = c; g_as.job = class_getInstanceVariable(c, "job");
    void *domain = ((void *(*)(void *, SEL, const char *))objc_msgSend)((void *)objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "Husk: not built yet");
    g_as.late = cp_send(((void *(*)(void *, SEL, void *, long, void *))objc_msgSend)((void *)objc_getClass("NSError"), sel_registerName("errorWithDomain:code:userInfo:"), domain, 1, NULL), "retain");
    for (int i = 0; i < 4; i++) g_as.q[i] = dispatch_queue_create("husk.metal", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    g_as.new_library = method_setImplementation(l, (IMP)as_new_library);
    g_as.new_pipeline = method_setImplementation(p, (IMP)as_new_pipeline);
}
