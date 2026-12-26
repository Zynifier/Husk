/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A pause that the engine never answers holds the main thread for two seconds at most, and the resume after it still gets there. */
#include "../../src/translation-layer-next/husk-tl-nativeactivity.c"

#include <assert.h>
void tl_log_line(const char *f, ...) { (void)f; }

static atomic_int paused, resumed; static bool hang;
static void on_pause(ANativeActivity *a) { (void)a; atomic_fetch_add(&paused, 1); while (hang) sleep(1); }
static void on_resume(ANativeActivity *a) { (void)a; atomic_fetch_add(&resumed, 1); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

int main(void)
{
    N.started = true; N.callbacks.onPause = (void *)on_pause; N.callbacks.onResume = (void *)on_resume;
    for (int i = 1; i <= 100; i++) {        /* answered: done by the time the call is back, in order, once each */
        tl_na_set_paused(true); tl_na_set_paused(true); assert(paused == i && resumed == i - 1);
        tl_na_set_paused(false); assert(resumed == i);
    }
    hang = true;
    double t = now(); tl_na_set_paused(true); t = now() - t;
    assert(paused == 101 && t > 1.5 && t < 4);
    tl_na_set_paused(false); assert(resumed == 101);
    puts("ue4_pause: ok");
}
