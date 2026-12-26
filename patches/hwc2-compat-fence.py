#!/usr/bin/env python3
"""Patch Halium 11's libhwc2_compat_layer.so (arm64) for Android 12+/13's android::Fence. Replaces the older
hwc2-compat-readfence.py, which only hid one symptom.

In Android 11 a Fence is 8 bytes, { int refcount; int fd; }, and the sp<Fence> code is inlined in this library. In
Android 13 the constructor in /system/lib64/libui.so writes { vtable; int refcount; int fd; }. The inlined code then
counts references in the low half of the vtable pointer, never reaches zero, and never frees anything:
  * two Fence objects (64 bytes of heap) per frame: 21 MB/hour at 90 fps, a tablet out of memory in about ten days;
  * one sync_file fd per frame: Sway at its fd limit after ten seconds.
Fix: give the library its own Android 11 Fence, by rewriting three PLT stubs (each 16 bytes, only used for Fence):
  Fence::Fence(int)              -> stp wzr, w1, [x0] ; ret
  Fence::dup() const             -> ldr w0, [x0, #4] ; b dup@plt
  android_fdsan_close_with_tag   -> b close@plt        (our constructor sets no fdsan tag)
Start from the ORIGINAL library, not from one patched by hwc2-compat-readfence.py.

Usage: hwc2-compat-fence.py ORIGINAL.so OUTPUT.so      (needs objdump)
"""
import re, struct, subprocess, sys

src, dst = sys.argv[1:3]
b = bytearray(open(src, "rb").read())
dis = subprocess.run(["objdump", "-d", src], capture_output=True, text=True, check=True).stdout
plt = {m[2]: int(m[1], 16) for m in re.finditer(r"^([0-9a-f]+) <(\S+?)@plt>:", dis, re.M)}
ph = struct.unpack_from("<Q", b, 32)[0]; n = struct.unpack_from("<H", b, 56)[0]
def off(va):
    for i in range(n):
        t, _, o, v, _, fs = struct.unpack_from("<IIQQQQ", b, ph + 56 * i)
        if t == 1 and v <= va < v + fs: return va - v + o
    sys.exit(f"no segment for {va:#x}")
def branch(a, to): return 0x14000000 | ((to - a) // 4 & 0x3FFFFFF)

if re.search(r"\bb9400e60\b.*\n.*\bd503201f\b.*\n.*\b2a0003f4\b", dis):
    sys.exit("this file has the old readfence patch; use the original")
if "android_fdsan_exchange_owner_tag" in dis:
    sys.exit("library sets fdsan tags itself: check by hand")
ctor, dup_, cl = (plt[k] for k in ("_ZN7android5FenceC1Ei", "_ZNK7android5Fence3dupEv", "android_fdsan_close_with_tag"))
for va, code in ((ctor, (0x2900041F, 0xD65F03C0)), (dup_, (0xB9400400, branch(dup_ + 4, plt["dup"]))), (cl, (branch(cl, plt["close"]),))):
    o = off(va)
    if struct.unpack_from("<I", b, o)[0] & 0x9F00001F != 0x90000010: sys.exit(f"no adrp x16 at {va:#x}: not a PLT stub")
    struct.pack_into(f"<{len(code)}I", b, o, *code)
open(dst, "wb").write(b); print("patched", hex(ctor), hex(dup_), hex(cl), "->", dst)
