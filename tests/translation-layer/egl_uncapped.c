/* A game drawing faster than the screen: it is never held up, and a frame goes to the screen once there is a buffer to go on with. */
#include "../../src/translation-layer-next/husk-tl-egl.c"
#include <assert.h>
void tl_log_line(const char *f, ...) { (void)f; }
static int presents, flushes;
static EGLBoolean fake_swap(EGLDisplay d, EGLSurface s) { (void)d; (void)s; presents++; return EGL_TRUE; }
static void fake_flush(void) { flushes++; }
static void *fake_proc(const char *n) { return strcmp(n, "glFlush") ? NULL : (void *)fake_flush; }
static void swaps(int n) { presents = 0; while (n--) w_eglSwapBuffers(NULL, NULL); }

/* a screen that gives a buffer back every 16 ms */
static void *fake_next(void *layer, SEL sel) { (void)sel; usleep(16000); return cp_send(cp_send(objc_getClass("NSObject"), "new"), "autorelease"); }
int main(void)
{
    a_eglSwapBuffers = fake_swap; a_eglGetProcAddress = (void *)fake_proc; E.ready = true;
    swaps(100); assert(presents == 100);                          /* other games: every swap goes through */
    atomic_store(&g_uncapped, true);
    swaps(5); assert(presents == 5);                              /* no buffer asked for yet */
    g_next.want = dispatch_semaphore_create(0); r_nextDrawable = fake_next; atomic_store(&g_next.layer, objc_getClass("NSObject"));
    pthread_t t; pthread_create(&t, NULL, next_drawable_thread, NULL);
    presents = 0;
    int frames = 0; dispatch_semaphore_signal(g_next.want);
    for (uint64_t end = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + 500000000ull; clock_gettime_nsec_np(CLOCK_UPTIME_RAW) < end; frames++) {
        int was = presents;
        w_eglSwapBuffers(NULL, NULL);
        if (presents != was) { cp_send(atomic_exchange(&g_next.ready, NULL), "release"); dispatch_semaphore_signal(g_next.want); }
        usleep(1000);
    }
    printf("frames %d, shown %d, only drawn %d\n", frames, presents, flushes);
    assert(frames > 200 && presents >= 15 && presents <= 32 && flushes == frames - presents);     /* the game at its own pace, the screen at its own */
    puts("egl_uncapped: ok");
}
