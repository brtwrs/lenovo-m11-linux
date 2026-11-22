#!/usr/bin/env python3
"""Patch Halium 11's libhwc2_compat_layer.so (arm64) so it stops leaking one fence fd per frame.

CommandReader::readFence() returns dup() of the fence fd it gets from the composer's HIDL reply. On the Tab M11
(Android 13 /system, Halium bionic) the original fd that binder installed in the process is never closed, so every
frame leaks a sync_file and Sway hits its fd limit (1024) after about ten seconds, then spins on accept().
This replaces that one `bl dup` with a `nop`: readFence() hands out the original fd, which CommandReader closes in
resetData(). Checked on the M11 with `ls /proc/$(pidof sway)/fd | wc -l` (stays ~70).

Usage: hwc2-compat-readfence.py /opt/hybris/android/lib64/libhwc2_compat_layer.so   (keeps a .orig copy)
"""
import shutil, struct, sys

LDR_W0_X19_12 = 0xb9400e60   # ldr w0, [x19, #12]   (native_handle->data[0])
MOV_W20_W0    = 0x2a0003f4   # mov w20, w0
NOP           = 0xd503201f

p = sys.argv[1]
b = bytearray(open(p, "rb").read())
hits = []
for off in range(0, len(b) - 12, 4):
    a, bl, c = struct.unpack_from("<III", b, off)
    if a == LDR_W0_X19_12 and (bl >> 26) == 0b100101 and c == MOV_W20_W0:
        hits.append(off + 4)
if len(hits) != 1:
    sys.exit(f"expected exactly one readFence dup call, found {len(hits)}: {[hex(h) for h in hits]} (already patched?)")
shutil.copy(p, p + ".orig")
struct.pack_into("<I", b, hits[0], NOP)
open(p, "wb").write(b)
print(f"patched bl dup at {hits[0]:#x}; original saved as {p}.orig")
