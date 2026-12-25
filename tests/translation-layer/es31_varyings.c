/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A 310 es vertex output and fragment input that share a location, but not a name, must share a name once written down to 300 es. */
#include "../../src/translation-layer-next/husk-tl-egl.c"

#include <assert.h>

static char *down(const char *src, bool vertex) { es31_bind rec[ES31_BINDS]; int n = 0; return es31_downgrade(src, strlen(src), vertex, rec, &n); }

static void driver_30(unsigned p, int *d) { (void)p; (void)d; }   /* an ES 3.0 driver: an unknown limit writes nothing */

int main(void)
{
    int limit = -1; g_es31_shim = true; r_glGetIntegerv = driver_30;
    w_glGetIntegerv(0x8263 /* GL_MAX_COMPUTE_UNIFORM_COMPONENTS */, &limit); assert(limit >= 1024);   /* ES 3.1's minimum */
    char *v = down("#version 310 es\n#define IO(Pos) layout(location=Pos) out\nlayout(location=0) in vec4 a;\nlayout(location=3) out vec4 var_T[2];\nvoid main(){}\n", true);
    char *f = down("#version 310 es\nlayout(location=3) flat in highp vec4 in_T[2];\nlayout(location=0) out vec4 o;\nvoid main(){}\n", false);
    assert(strstr(v, "#define var_T husk_v3\n") && strstr(v, " out vec4 var_T[2];"));
    assert(strstr(f, "#define in_T husk_v3\n") && strstr(f, " flat in highp vec4 in_T[2];"));
    assert(strstr(v, "layout(location=0) in vec4 a;") && strstr(f, "layout(location=0) out vec4 o;"));   /* 3.0 takes these */
    assert(strstr(v, "#define IO(Pos) layout(location=Pos) out\n"));                                      /* a macro is left alone */
    assert(!strstr(v, "location=3") && !strstr(f, "location=3"));
    free(v); free(f);
    puts("es31_varyings: ok");
    return 0;
}
