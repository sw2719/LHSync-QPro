#!/usr/bin/env python3
"""LHSync QPro: builds front.c into one flat code image and fills it into lhsight.js.

    python front_image.py --cc <NDK clang> --src front.c --js <lhsight.js with @FRONT_IMG@> --out <lhsight.js> --tmp <dir>

front.c is built as a shared library with no libc, then laid out by its loadable segments the way a loader would. The
build is refused if anything in it would need a relocation or an import: lhsight.js copies the image into executable
memory and calls front_scan in it, so it has to run wherever it lands. @FRONT_IMG@ becomes the image in base64,
@FRONT_OFF@ the offset of front_scan.
"""
import argparse
import base64
import os
import struct
import subprocess
import sys


def image(cc, src, tmp):
    so = os.path.join(tmp, "front.so")
    subprocess.run([cc, "--target=aarch64-linux-android29", "-O2", "-fPIC", "-ffreestanding", "-fno-stack-protector",
                    "-fvisibility=hidden", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables", "-nostdlib", "-shared",
                    "-Wl,-Bsymbolic", "-Wl,-z,defs", "-Wl,-z,max-page-size=4096", "-Wall", "-o", so, src], check=True)
    bindir = os.path.dirname(cc)
    readelf = os.path.join(bindir, "llvm-readelf.exe" if os.name == "nt" else "llvm-readelf")
    relocs = subprocess.run([readelf, "-r", so], capture_output=True, text=True, check=True).stdout
    if "R_AARCH64" in relocs:
        sys.exit("front.c needs relocations: it can't run as a flat image\n" + relocs)
    elf = open(so, "rb").read()
    phoff, = struct.unpack_from("<Q", elf, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", elf, 0x36)
    loads = []
    for i in range(phnum):
        p_type, _, p_offset, p_vaddr, _, p_filesz, p_memsz, _ = struct.unpack_from("<IIQQQQQQ", elf, phoff + i * phentsize)
        if p_type == 1:  # PT_LOAD
            loads.append((p_offset, p_vaddr, p_filesz, p_memsz))
    img = bytearray(max(v + m for _, v, _, m in loads))
    for off, vaddr, filesz, _ in loads:
        img[vaddr:vaddr + filesz] = elf[off:off + filesz]
    syms = subprocess.run([readelf, "--dyn-syms", "-W", so], capture_output=True, text=True, check=True).stdout
    off = [int(f[1], 16) for f in (l.split() for l in syms.splitlines())
           if len(f) >= 8 and f[3] == "FUNC" and f[6] != "UND" and f[7] == "front_scan"]
    if len(off) != 1:
        sys.exit("front.c: no front_scan export\n" + syms)
    return base64.b64encode(bytes(img)).decode(), off[0]


def main():
    ap = argparse.ArgumentParser()
    for a in ("--cc", "--src", "--js", "--out", "--tmp"):
        ap.add_argument(a, required=True)
    o = ap.parse_args()
    os.makedirs(o.tmp, exist_ok=True)
    b64, off = image(o.cc, o.src, o.tmp)
    js = open(o.js, encoding="utf-8").read()
    if "@FRONT_IMG@" not in js or "@FRONT_OFF@" not in js:
        sys.exit("front_image: the script holds no @FRONT_IMG@ / @FRONT_OFF@")
    js = js.replace("@FRONT_IMG@", b64).replace("@FRONT_OFF@", str(off))
    with open(o.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(js)
    print("front_image: %d bytes of code, front_scan at %d" % (len(base64.b64decode(b64)), off))


main()
