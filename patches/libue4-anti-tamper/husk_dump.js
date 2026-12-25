/*
 * husk_dump.js  —  diagnose the poisoned VM dispatch in the husk/libUE4 dylib
 *
 * Load into the running app with Frida (gadget or attach). It will:
 *   - find the libUE4 dylib module
 *   - at the dispatch block (file off 0xf00ba38) dump the runtime index + the
 *     live handler table, and compare the table to the clean on-disk values
 *   - at the fatal `blr` (0xf00ba4c) log the computed target and whether it is
 *     inside the module
 *   - catch the crash and dump final register/backtrace state
 *
 * Paste back the first 2-3 "#" blocks and the [EXC] block.
 */

// ---- offsets (dylib file offset == image offset; __TEXT vmaddr 0) ----
const OFF_FUNC   = 0xf00b8d0;   // function entry
const OFF_INDEX  = 0xf00ba38;   // ldr w8,[sp,#0x50] ; adrp x9 ; add x9,#0xfc8 ; add x8,x9,x8
const OFF_BLR    = 0xf00ba4c;   // blr x8   (the crash)

// ---- clean table values from the on-disk file (table32[0..15], little-endian u32) ----
const CLEAN = [
  0xfb8e2ceb,0x6e031fb6,0x6e70fff2,0xd43ece63,
  0x4241edcd,0xb0b2edbf,0xc3701ed7,0x05b20c78,
  0xb664fa37,0x7bc39eaa,0x8175aade,0x37daa515,
  0x31506b55,0xb2c6162b,0xeaa0bb40,0xcaf3bb48
];

function findMod() {
  let m = Process.findModuleByName("aot-v10-0e6f177406fffd23-libUE4.so.dylib");
  if (m) return m;
  const all = Process.enumerateModules();
  for (const x of all) if (x.name.indexOf("libUE4") !== -1) return x;
  for (const x of all) if (x.name.indexOf("aot-") !== -1 && x.size > 0x8000000) return x;
  return null;
}

const m = findMod();
if (!m) { console.log("[!] libUE4 dylib not found. modules:"); Process.enumerateModules().slice(0,40).forEach(x=>console.log("   "+x.name+"  "+x.base+"  "+x.size)); }
else {
  console.log("[+] module " + m.name);
  console.log("[+] base   " + m.base + "   size 0x" + m.size.toString(16) + "   end " + m.base.add(m.size));
  const relFn = m.base.add(OFF_FUNC);
  const relIx = m.base.add(OFF_INDEX);
  const relBl = m.base.add(OFF_BLR);
  console.log("[+] func@"+relFn+"  index@"+relIx+"  blr@"+relBl);

  let nEntry = 0, nIx = 0, nBl = 0;

  try {
    Interceptor.attach(relFn, function () {
      if (nEntry++ < 5) console.log("\n[entry #"+nEntry+"] x0(object)="+this.context.x0);
    });
  } catch (e) { console.log("attach func failed: "+e); }

  Interceptor.attach(relIx, function () {
    if (nIx++ >= 6) return;
    const sp  = this.context.sp;
    const idx = sp.add(0x50).readU32();
    const x9  = this.context.x9;              // handler-table base at runtime
    console.log("\n#"+nIx+"  index=0x"+idx.toString(16)+"   x9(table_base)="+x9);
    // compute target the code will form:  x8 = x9 + idx
    const tgt = x9.add(idx >>> 0);
    const inMod = tgt.compare(m.base) >= 0 && tgt.compare(m.base.add(m.size)) < 0;
    console.log("    target = x9+index = "+tgt+"   inModule="+inMod);
    // dump + compare the live table
    try {
      let diff = [];
      for (let i = 0; i < 16; i++) {
        const v = x9.add(i*4).readU32() >>> 0;
        if (v !== (CLEAN[i] >>> 0)) diff.push(i+":0x"+v.toString(16)+"(clean 0x"+(CLEAN[i]>>>0).toString(16)+")");
      }
      console.log("    table vs clean: " + (diff.length ? "POISONED -> "+diff.join("  ") : "matches clean file"));
      console.log(hexdump(x9, {length: 64, ansi: false}));
    } catch (e) { console.log("    table read failed: "+e); }
  });

  Interceptor.attach(relBl, function () {
    if (nBl++ >= 6) return;
    const x8 = this.context.x8;
    const inMod = x8.compare(m.base) >= 0 && x8.compare(m.base.add(m.size)) < 0;
    console.log("    [blr] x8(target)="+x8+"   inModule="+inMod+"   rel=0x"+(inMod?x8.sub(m.base).toString(16):"OUTSIDE"));
  });

  Process.setExceptionHandler(function (d) {
    const pc = d.context.pc, lr = d.context.lr, x8 = d.context.x8;
    const rel = (p) => (p.compare(m.base) >= 0 && p.compare(m.base.add(m.size)) < 0) ? ("libUE4+0x"+p.sub(m.base).toString(16)) : (""+p);
    console.log("\n[EXC] "+d.type+" @ "+d.address);
    console.log("      pc="+pc+" ("+rel(pc)+")");
    console.log("      x8="+x8+" ("+rel(x8)+")");
    console.log("      lr="+lr+" ("+rel(lr)+")");
    try {
      console.log("      bt:");
      Thread.backtrace(d.context, Backtracer.ACCURATE).slice(0,10).forEach(a=>console.log("        "+rel(a)));
    } catch (e) {}
    return false; // let it crash as usual
  });
  console.log("[+] hooks installed; reproduce the crash now.");
}
