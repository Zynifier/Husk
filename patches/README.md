# Patches

## `husk-qemu-ios-jit.patch`

Husk's own. Diverts `tcg/region.c`'s split-W^X allocator to
`alloc_code_gen_buffer_splitwx_husk_ios()` on iOS, which sources the executable
half from StikDebug rather than allocating it locally (TXM forbids the latter).
Applied by `scripts/integrate_husk.sh` along with copying `src/ios-jit/*` into the
QEMU tree.

GPL-2.0-or-later, same as the file it patches.

## `husk-spirv-cross-zero-init-stride.patch`

Husk's own, against SPIRV-Cross at the revision MoltenVK pins. When a compute shader's
shared memory has a zero initializer (DXVK's groupshared variables), the MSL backend
zeroes it in a loop whose stride it wrote as `gl_WorkGroupSize`, which is only declared
when the shader uses the WorkgroupSize builtin. The Metal compile then failed and the
pipeline was dropped. The stride now comes from LocalSize / LocalSizeId when there is no
such builtin. Applied by `scripts/build_moltenvk_ios.sh`.

Apache-2.0, same as the file it patches.

## `qemu-10.0.12-utm.patch`, `pixman-0.38.0.patch`, `libslirp-v4.9.1.patch`

Not ours. Taken verbatim from UTM's `patches/` directory
(https://github.com/utmapp/UTM), vendored so the build is reproducible without
cloning UTM.

These are patches against QEMU, pixman and libslirp, so they carry those
projects' licences rather than UTM's own Apache-2.0 — the QEMU patch is
GPL-2.0. This distinction matters: UTM's *application* code is Apache-2.0, which
is incompatible with GPLv2 and must not be copied into Husk. See
`docs/01-licensing.md`.

UTM's build script (`scripts/build_dependencies.sh`), which Husk's
`scripts/build_ios.sh` borrows its toolchain setup from, is ISC-licensed
(credited to Angelo Haller, 2014) and therefore permissive.

## `libue4-anti-tamper/`

Not a source patch — a tool that patches a **game's own** `libUE4.so` so it runs
under Husk. Some Unreal Engine 4 titles ship a VMProtect-style integrity guard that,
under Husk's AOT translation, computes an unmapped indirect-branch target and crashes
the game on launch (`EXC_BAD_ACCESS` / `CODESIGNING "Invalid Page"`). The patcher
short-circuits each guard function so it returns right after its prologue, before the
poisoned dispatch runs.

- `patch_libue4_so.py` — offset-independent patcher (needs `capstone` + `numpy`).
- `husk_dump.js` — Frida diagnostic for locating the poisoned dispatch at runtime.

See [`libue4-anti-tamper/README.md`](libue4-anti-tamper/README.md) for the full
write-up and usage. Patches a copyrighted game binary you own a copy of; the result
is for your own device and must not be distributed.
