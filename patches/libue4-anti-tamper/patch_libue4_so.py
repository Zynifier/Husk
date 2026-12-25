#!/usr/bin/env python3
"""
patch_libue4_so.py -- neutralize husk.direct AOT anti-tamper crashes in a UE4 libUE4.so (ARM64 ELF).

Protection: a set of VMProtect-style functions dispatch control flow with indirect branches whose
target is computed as  arena_table_base + index . Under husk's AOT translation that target is an
unmapped  table + ~4 GB  address, so the branch faults (EXC_BAD_ACCESS / CODESIGNING "Invalid
Page"). We make each such function return immediately after its prologue, so none of its obfuscated
dispatches (blr, br, or an address reloaded from the stack) can run.

WHY WE ANALYZE THE DYLIB, NOT libUE4.so:
  husk re-AOTs libUE4.so into a Mach-O dylib at launch and REWRITES adrp/add data pointers during
  relayout, so in libUE4.so's own address space the arena is not a single page (detection
  fragments). In the dylib the arena is unified (it is the faulting x9 page, e.g. 0x25f63000).
  husk DOES preserve the non-pointer code bytes at  dylib_vaddr = libUE4.so_file_offset + 0x5000 ,
  and the injected trampoline is position-independent, so we detect on the dylib and patch
  libUE4.so by that fixed mapping. The entry is found by its prologue (identical bytes in both
  files).

Usage:
  py patch_libue4_so.py <in libUE4.so> <out libUE4.patched.so> <reference husk dylib> [--arena 0xPAGE[,0xPAGE...]] [--map 0x5000]

  --arena : dylib page(s) of the arena. Default 0x25f63000,0x25f64000. Derive from a crash:
            arena_page = (faulting address/x9) - dylib_load_base, rounded down to a page.
  --map   : dylib_vaddr - libUE4.so_file_offset for code (default 0x5000; verify via a shared prologue).

Requires: capstone, numpy.   Full write-up: README.md
"""
import sys, capstone, numpy as np, bisect

DELTA_SO  = 0x1000   # libUE4.so: vaddr = file_offset + 0x1000 (for prologue scan display only)
CAP       = 0x6000
PROLOGUE  = bytes.fromhex("fc57bda9f44f01a9fd7b02a9fd830091")  # stp x28,x21,[sp,#-0x30]!;stp x20,x19,[sp,#0x10];stp x29,x30,[sp,#0x20];add x29,sp,#0x20
INJECT    = 16
# ldp x20,x19,[x29,#-0x10]; ldp x28,x21,[x29,#-0x20]; add sp,x29,#0x10; ldp x29,x30,[sp,#-0x10]; ret
TRAMP     = bytes.fromhex("b44f7fa9bc577ea9bf430091fd7b7fa9c0035fd6")

md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_LITTLE_ENDIAN); md.detail = True
IMM = capstone.CS_OP_IMM; REG = capstone.CS_OP_REG
PROP = {'add','sub','eor','and','orr','eon','orn','bic','mul','madd','adds','subs'}  # taint-propagating ALU
NOCLOBBER = {'str','strb','strh','stur','sturb','sturh','stp','stnp','cmp','cmn','tst','ccmp',
             'b','br','blr','bl','ret','cbz','cbnz','tbz','tbnz'}

def adrp_page(w, va):
    if (w & 0x9f000000) != 0x90000000: return None
    immlo = (w >> 29) & 3; immhi = (w >> 5) & 0x7ffff
    imm = (immhi << 2) | immlo
    if imm & (1 << 20): imm -= (1 << 21)
    return ((va & ~0xfff) + (imm << 12)) & 0xffffffffffff

def prologue_offsets(buf):
    out, i = [], buf.find(PROLOGUE)
    while i != -1:
        if i % 4 == 0: out.append(i)
        i = buf.find(PROLOGUE, i + 1)
    out.sort(); return out

def branches_to_arena(dy, start, end, arena):
    """Return the set of dispatch kinds ('br'/'blr') in [start,end) whose target register is
    tainted (through adrp + ALU/mov, stores do NOT clobber) by an arena page."""
    taint = {}; kinds = set()
    for a in md.disasm(dy[start:end], start):      # dylib vaddr == file offset in __TEXT
        m, ops = a.mnemonic, a.operands
        if m == 'adrp':
            p = adrp_page(int.from_bytes(dy[a.address:a.address+4], 'little'), a.address)
            if p is not None: taint[ops[0].reg] = p
            else: taint.pop(ops[0].reg, None)
        elif m in PROP and len(ops) >= 2:
            dst = ops[0].reg; pg = None
            for o in ops[1:]:
                if o.type == REG and o.reg in taint: pg = taint[o.reg]; break
            if pg is not None: taint[dst] = pg
            else: taint.pop(dst, None)
        elif m == 'mov' and len(ops) == 2 and ops[1].type == REG:
            if ops[1].reg in taint: taint[ops[0].reg] = taint[ops[1].reg]
            else: taint.pop(ops[0].reg, None)
        elif m in ('br', 'blr'):
            if taint.get(ops[0].reg) in arena: kinds.add(m)
        elif m not in NOCLOBBER and ops and ops[0].type == REG:
            taint.pop(ops[0].reg, None)
    return kinds

def main():
    pos = [a for a in sys.argv[1:] if not a.startswith('--')]
    def opt(name, default):
        for i, a in enumerate(sys.argv):
            if a == name: return sys.argv[i+1]
        return default
    if len(pos) != 3:
        print(__doc__); sys.exit(1)
    so_path, out_path, dy_path = pos
    arena = {int(x, 16) & ~0xfff for x in opt('--arena', '0x25f63000,0x25f64000').split(',')}
    MAP = int(opt('--map', '0x5000'), 16)

    so = open(so_path, 'rb').read()
    dy = open(dy_path, 'rb').read()
    arr = np.frombuffer(dy[:len(dy) - (len(dy) % 4)], dtype='<u4')
    print("arena pages: %s   map(dylib-libUE4.so)=0x%x" % (",".join("0x%x" % p for p in sorted(arena)), MAP), flush=True)

    funcs = prologue_offsets(dy)
    print("prologue functions in dylib: %d" % len(funcs), flush=True)

    # prefilter: dylib functions that reference an arena page via adrp
    cand = set()
    for i in np.nonzero((arr & 0x9f000000) == 0x90000000)[0]:
        fo = int(i) * 4
        if adrp_page(int(arr[i]), fo) in arena:
            j = bisect.bisect_right(funcs, fo) - 1
            if j >= 0 and fo - funcs[j] < CAP: cand.add(funcs[j])
    print("functions referencing arena: %d" % len(cand), flush=True)

    lethal = []
    for s in sorted(cand):
        j = funcs.index(s)
        end = min(funcs[j+1] if j+1 < len(funcs) else len(dy), s + CAP, len(dy))
        k = branches_to_arena(dy, s, end, arena)
        if k:
            lethal.append((s, "/".join(sorted(k))))
    print("lethal functions (branch to arena): %d" % len(lethal), flush=True)

    out = bytearray(so); bad = []
    for dve, kind in lethal:
        sof = dve - MAP
        if not (0 <= sof and so[sof:sof+16] == PROLOGUE):
            bad.append(dve); continue
        out[sof+INJECT:sof+INJECT+len(TRAMP)] = TRAMP
        print("  dylib 0x%08x -> libUE4.so 0x%08x  inject 0x%08x  (%s)" % (dve, sof, sof+INJECT, kind), flush=True)
    if bad:
        print("ABORT: prologue mismatch at libUE4.so for: %s (wrong --map?)" % ",".join("0x%x"%b for b in bad)); sys.exit(3)
    assert len(out) == len(so)
    open(out_path, 'wb').write(out)
    print("wrote %s (%d bytes, %d functions patched)" % (out_path, len(out), len(lethal)), flush=True)

if __name__ == '__main__':
    main()
