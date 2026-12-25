# libUE4.so anti-tamper patch

Some Unreal Engine 4 titles ship `libUE4.so` with a VMProtect-style integrity
guard. Under Husk's AOT translation that guard computes an unmapped branch target
and the game crashes on launch. This folder neutralizes the guard so the APK runs
under Husk.

- `patch_libue4_so.py` — reproducible, offset-independent patcher.
- `husk_dump.js` — Frida diagnostic for locating the poisoned dispatch at runtime.

> The file is the game's own `libUE4.so` (the ARM64 Android ELF inside the APK,
> `lib/arm64-v8a/libUE4.so`). Earlier drafts of these notes called it `so.so`;
> that was only a local placeholder filename — the real target is `libUE4.so`.

---

## 1. The crash / protection mechanism

Runtime: **husk.direct** (`com.husk.direct.*`) AOT-translates this ELF into an iOS
Mach-O dylib (`aot-v10-<hash>-libUE4.so.dylib`) at launch. You swap `libUE4.so` on
the device; husk re-AOTs the swapped file every launch (confirmed: the dylib
UUID/hash changes after each swap), so **`libUE4.so` is the real patch target**, not
the generated dylib. The dylib is only used here for *analysis* (it is husk's actual
output and is where the crash addresses live).

Signal: `EXC_BAD_ACCESS` / `KERN_PROTECTION_FAILURE`, termination `CODESIGNING "Invalid
Page"`, ktriage `Failed to fault in a page with execute permissions`. The faulting
thread's `pc`/`far` is a very high address of the form **`0x71xx_xxxx_xx`**, equal to
an **arena table base `0x70_25f63xxx` plus a ~4 GB index** (registers at the crash:
`x9 = 0x70_25f63exx` = arena, `x8 = x9 + huge_index` = the bad target, then an indirect
branch to `x8`).

This is VMProtect-style **control-flow-flattened / virtualized** code acting as an
integrity guard. A protected function computes indirect-branch targets as
`arena_base + index`. On an untouched, correctly-signed image those land on real code;
under husk's AOT (and once `libUE4.so` is modified = "tamper") the target is an unmapped
`table + ~4 GB` address and the branch faults. **husk can never map that target** (the
base is a host address above all executable memory, the index is guest-scaled), so no
edit to the table or index can make the branch land on real code — the function must be
stopped before it reaches the dispatch.

### Two dispatch styles (the key gotcha)
Protected functions dispatch via **both**:
- `blr x8` — after `adrp x9,#arena; add x9,x9,#off; add x8,x9,x8; str x8,[x20,#…]; blr x8`
  (note the `str` sits between the `add` and the `blr`).
- `br x8`  — after an obfuscated add such as `and x9,x8,x11; mov x10,#2; mul x9,x9,x10;
  eor x8,x8,x11; add x8,x8,x9; br x8`, which is just an obfuscated `x8 = x8 + x11`
  (identity `(a^b) + 2*(a&b) == a + b`), where `x11` carries the arena base.

A patch that only neutralizes `blr` sites leaves the `br` paths live — the function still
faults with the same backtrace but a different (LCG-driven) index. Diagnostic tell: a `blr`
pushes a return address (crash frame1 would be *inside* the function, `lr` = instr-after-blr);
a `br` pushes nothing, so frame1 is the function's **caller** (via the frame pointer) and `lr`
holds an unrelated earlier value. Our crashes showed the `br` signature (e.g. `lr = …2ee2e5bc`).

---

## 2. The fix

Make each lethal function **return immediately after its prologue**, before any dispatch
(blr, br, or an address reloaded from the stack) can run, reusing the function's own frame
teardown so registers and `sp` are restored exactly.

### 2a. Shared prologue signature (16 bytes)
Every protected function starts with:
```
fc 57 bd a9   stp x28, x21, [sp, #-0x30]!
f4 4f 01 a9   stp x20, x19, [sp, #0x10]
fd 7b 02 a9   stp x29, x30, [sp, #0x20]
fd 83 00 91   add x29, sp, #0x20
```
(220 functions in this build share it — the prologue alone is **not** sufficient to flag a
function; see 2b.)

### 2b. Lethal-function test
A function is **lethal** iff it has the prologue **and** contains an indirect branch (`br` or
`blr`) whose target register is **tainted by an `adrp` to the arena page** (taint follows
`adrp` → `add/sub/eor/and/orr/mul/mov`; **stores do not clobber** the source register — the
`str` between `add` and `blr` tripped an earlier version of the tool). Functions that only
*read* arena data via `ldr`/`str` are **not** lethal: husk maps data pages fine.

### 2c. Injection point
Patch at **entry + 16** (the `sub sp,sp,#N` slot). After the 4-instruction prologue, `x29` is
set (`add x29,sp,#0x20`) and x28/x21/x20/x19/x29/x30 are saved, so the teardown is valid there.

### 2d. The trampoline (20 bytes, frame-pointer clean return, sp-independent)
```
b4 4f 7f a9   ldp x20, x19, [x29, #-0x10]
bc 57 7e a9   ldp x28, x21, [x29, #-0x20]
bf 43 00 91   add sp, x29, #0x10
fd 7b 7f a9   ldp x29, x30, [sp, #-0x10]
c0 03 5f d6   ret
```
Restores callee-saved registers and `sp` from `x29` (independent of the `sub sp,#N` we
overwrite), then returns. `x0` is left as-is; every caller ignores it (callers are small
state-machine switches: `mov x0,x19; bl <fn>; …; strb <state>`).

Why this and not alternatives: `nop`-ing a dispatch makes the VM loop forever (freeze); a bare
prologue `ret` was unreliable in testing; returning from one dispatch site covered only that one
path (the `br` paths still faulted). Post-prologue clean-return is the proven mechanism applied
early enough to cover **all** paths in the function at once.

---

## 3. Why analysis is done on the dylib, not libUE4.so

husk **rewrites `adrp`/`add` data-pointer immediates** during relayout, so in `libUE4.so`'s own
address space the arena is not a single page and libUE4.so-native detection fragments. In the
**dylib** (husk's AOT output) the arena is unified — it is exactly the faulting `x9` page
(`0x25f63000`, with `0x25f64000` adjacent). husk **preserves the non-pointer code bytes** at
`dylib_vaddr = libUE4.so_file_offset + 0x5000` (verified: the prologue and the `sub sp` at every
injection point match byte-for-byte), and the trampoline is position-independent. So:

1. detect lethal functions in the dylib (arena = faulting `x9` page),
2. map each dylib entry to libUE4.so: **`libUE4.so_file = dylib_entry − 0x5000`**,
3. the entry is re-found by its prologue (identical bytes in both files), and patched at +16.

(Other offsets, for reference: libUE4.so exec vaddr = file offset + `0x1000`; dylib vaddr =
libUE4.so exec vaddr + `0x4000` = libUE4.so file offset + `0x5000`.)

---

## 4. Patched functions in THIS build (6)

Confirmed lethal: prologue + an `adrp 0x25f63000; …; add xT,arena,xI; blr/br xT` dispatch.

| # | libUE4.so entry | inject @ (libUE4.so) | dylib entry | dispatch |
|---|-----------------|----------------------|-------------|----------|
| 1 | `0x0f0054d8` | `0x0f0054e8` | `0x0f00a4d8` | blr + br  ← the recurring crash |
| 2 | `0x0f0068d0` | `0x0f0068e0` | `0x0f00b8d0` | blr |
| 3 | `0x0f02d370` | `0x0f02d380` | `0x0f032370` | blr |
| 4 | `0x0f02e598` | `0x0f02e5a8` | `0x0f033598` | blr + br |
| 5 | `0x0f036364` | `0x0f036374` | `0x0f03b364` | blr |
| 6 | `0x0f037f24` | `0x0f037f34` | `0x0f03cf24` | blr |

**Left unpatched on purpose** — these reference the arena page but only as a **data load**
(`adrp arena; ldr …`), never as a branch target, so they run correctly under husk and must not
be neutered: dylib `0x0efc1af8`, `0x0efcbb1c`, `0x0f00fa9c`, `0x0f0268c0`.
(`0x0efcbb1c` reads the arena 10× via `ldr` and does only intra-function obfuscated/jump-table
branches — an earlier draft wrongly flagged it; it is **not** patched.)

Arena page (dylib vaddr): `0x25f63000` (+ adjacent `0x25f64000`).
Patch footprint: 6 × 20 bytes; file size unchanged (314,944,824 bytes).

---

## 5. Reproducing / applying to other versions

Offsets differ per build, so drive everything from the patterns, not the table above.

```sh
py patch_libue4_so.py <in libUE4.so> <out libUE4.patched.so> <reference husk dylib> \
      [--arena 0xPAGE[,0xPAGE...]] [--map 0x5000]
```
- Get one `aot-v10-<hash>-libUE4.so.dylib` that husk generated from the target `libUE4.so`
  (any recent one; the code layout is stable across hashes).
- `--arena` is the dylib arena page(s). Default `0x25f63000,0x25f64000`. Derive from a crash:
  `arena_page = (faulting address or x9) − dylib_load_base`, rounded down to a 0x1000 page.
- `--map` is `dylib_vaddr − libUE4.so_file_offset` for code (default `0x5000`). Verify by checking
  a shared prologue: `libUE4.so[fo:fo+16] == dylib[fo+0x5000:+16]`.

The tool: finds the 16-byte prologue in the dylib → keeps functions that `adrp` the arena →
keeps those whose `br`/`blr` target is arena-tainted (stores don't clobber; ALU/mov propagate) →
maps each entry to libUE4.so (`−map`), checks the prologue matches, writes the trampoline at +16.

Caveats:
- If a future build changes the prologue (different VMProtect frame), re-derive the 16-byte
  signature from any one lethal function and update `PROLOGUE`; the trampoline assumes this exact
  frame (saves x28/x21, x20/x19, x29/x30 with `add x29,sp,#0x20`). If the saved-register set
  changes, rebuild the teardown to match, and move the injection if instruction 4 is not
  `add x29,sp,#0x20`.
- These functions are short-circuited (do no work). Safe here because they are anti-tamper guards
  whose only effect is "continue vs fault". Keep the candidate set small and arena-anchored; do
  **not** fall back to generic heuristics (density / any-indirect-branch) — this binary is
  pervasively virtualized and those flag hundreds of legitimate switch functions.
- If a new crash appears at a **different** arena page after this patch, read its `x9`, add that
  page to `--arena`, and re-run. (So far only `0x25f63000` has been observed.)

---

## 6. Diagnosing with Frida (`husk_dump.js`)

`husk_dump.js` attaches to the running app, finds the `libUE4` dylib, and at the dispatch block
dumps the runtime index and the live handler table, comparing it against the clean on-disk
values. It logs the computed `blr` target and whether it lands inside the module, and installs an
exception handler that dumps the final register/backtrace state on the crash.

Load it with Frida (gadget or attach) and reproduce the crash; the offsets at the top
(`OFF_FUNC`, `OFF_INDEX`, `OFF_BLR`) and the `CLEAN[]` table are per-build and taken from the
dylib being analyzed — update them for a new build.

---

## 7. Verification

After patching, each `entry+16` disassembles as `ldp / ldp / add sp / ldp / ret`, the output is
the same size as the input, and only the 6 × 20-byte windows differ from pristine `libUE4.so`
(≈114 bytes, i.e. 120 minus coincidental byte matches). `patch_libue4_so.py` prints the mapping
and aborts if any mapped entry's prologue does not match (which would indicate a wrong `--map`).
