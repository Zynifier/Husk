/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GMalloc is found from the engine's operator delete, and the allocator put there keeps FMalloc's contract. */
#include "../../src/translation-layer-next/husk-tl-nativeactivity.c"

#include <assert.h>
void tl_log_line(const char *f, ...) { (void)f; }

void *gmalloc_here;
extern const uint32_t delete_ok[], delete_other[];
__asm__(".text\n.p2align 2\n"
        "_delete_ok: b 1f\n nop\n1: cbz x0, 2f\n adrp x8, _gmalloc_here@PAGE\n mov x1, x0\n ldr x0, [x8, _gmalloc_here@PAGEOFF]\n cbz x0, 2f\n ldr x8, [x0]\n ldr x2, [x8, #0x38]\n br x2\n2: ret\n"
        "_delete_other: adrp x8, _gmalloc_here@PAGE\n ldr x0, [x8, _gmalloc_here@PAGEOFF]\n ldr x8, [x0]\n ldr x2, [x8, #0x28]\n br x2\n");

int main(void)
{
    assert(find_gmalloc(delete_ok) == &gmalloc_here);
    assert(!find_gmalloc(delete_other) && !find_gmalloc(NULL));       /* another FMalloc layout is left alone */
    assert(um_vtable[0x18 / 8] == um_malloc && um_vtable[0x38 / 8] == um_free && um_vtable[0x88 / 8] == um_yes && sizeof(um_vtable) == 0xA0);

    char *p = um_malloc(NULL, 100, 0); memset(p, 7, 100);
    p = um_realloc(NULL, p, 5000, 4096);
    assert(((uintptr_t)p & 4095) == 0 && p[0] == 7 && p[99] == 7);
    size_t n = 0; assert(um_size(NULL, p, &n) && n >= 5000);
    assert(!um_realloc(NULL, p, 0, 0));
    /* a small block freed either way keeps its contents, and its address to itself, for a while, but not for ever */
    for (int way = 0; way < 2; way++) {
        char *d = um_malloc(NULL, 32, 0); memset(d, 9, 32);
        if (way) um_free(NULL, d); else um_realloc(NULL, d, 0, 0);
        for (int i = 0; i < 1000; i++) { char *o = um_malloc(NULL, 32, 0); assert(o != d); memset(o, 1, 32); um_free(NULL, o); }
        for (int i = 0; i < 32; i++) assert(d[i] == 9);
        bool held = false;
        for (unsigned i = 0; i < UM_WAIT; i++) um_free(NULL, um_malloc(NULL, 64, 0));   /* another size: never d again */
        for (unsigned i = 0; i < UM_WAIT; i++) held |= g_um_wait[i] == d;
        assert(!held);
    }
    /* saved shaders from before the heap fix go once; what the engine saves after that stays */
    char data[] = "/tmp/ue4shXXXXXX", cache[200], file[260], cmd[260]; assert(mkdtemp(data));
    snprintf(cache, sizeof(cache), "%s/ProgramBinaryCache", data); snprintf(file, sizeof(file), "%s/GLSL", cache); mkdir(cache, 0755);
    fclose(fopen(file, "w")); drop_old_shaders(data, data); assert(access(file, F_OK) != 0);
    fclose(fopen(file, "w")); drop_old_shaders(data, data); assert(access(file, F_OK) == 0);
    snprintf(cmd, sizeof(cmd), "%s/.shaders-8", data); unlink(cmd); unlink(file); rmdir(cache); rmdir(data);
    puts("ue4_malloc: ok");
    return 0;
}
