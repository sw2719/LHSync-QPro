"""Builds the LHSync Magisk module: out/LHSync-quest-module-<version>.zip

  lhsyncd       ../src/headset/lhsyncd.c (shared with the Steam Frame) + src/quest.c, NDK clang for arm64 (Android 10+)
  lhsight.js    src/lhsight.js with src/lhsight.c inlined (Frida CModule), no time limit, and src/front.c as a flat code
                image (NDK clang -O2: no imports, globals or relocations, so lhsight.js can copy it into executable memory)
  frida-inject  Frida 17.10.0 android-arm64, downloaded once from Frida's GitHub release into frida/ (checked by hash)

The NDK comes from ANDROID_NDK_HOME / ANDROID_NDK_ROOT, else the newest one in the Android SDK (ANDROID_HOME or
%LOCALAPPDATA%/Android/Sdk).
"""
import base64
import glob
import hashlib
import lzma
import os
import re
import struct
import subprocess
import sys
import urllib.request
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "out")
HEADSET = os.path.join(os.path.dirname(HERE), "src", "headset")
with open(os.path.join(os.path.dirname(HERE), "src", "common", "qlhs_status.h"), encoding="utf-8") as _h:
    VERSION = "v" + re.search(r'#define QLHS_RELEASE "([^"]+)"', _h.read()).group(1)  # the driver's
CODE = 8
# 17.10.0 android-arm64, the build lhsight was developed on. 17.19.0 crashed the sensors HAL on injection (SIGSEGV in
# its bootstrap thread), so test any upgrade before shipping it.
FRIDA_VERSION = "17.10.0"
FRIDA_URL = f"https://github.com/frida/frida/releases/download/{FRIDA_VERSION}/frida-inject-{FRIDA_VERSION}-android-arm64.xz"
FRIDA_SHA256 = "b71f0d1a75e444605ae57cdf80f21256ed056082f559dcecdb72ab8838549fb8"  # the unpacked binary
FRIDA_INJECT = os.path.join(HERE, "frida", f"frida-inject-{FRIDA_VERSION}")


def lf(text):
    return text.replace("\r\n", "\n").encode("utf-8")


def clang():
    ndk = os.environ.get("ANDROID_NDK_HOME") or os.environ.get("ANDROID_NDK_ROOT")
    if not ndk:
        sdk = os.environ.get("ANDROID_HOME") or os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk")
        found = sorted(glob.glob(os.path.join(sdk, "ndk", "*")))
        ndk = found[-1] if found else ""
    exe = os.path.join(ndk, "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang.exe")
    if not os.path.exists(exe):
        sys.exit("Android NDK not found: set ANDROID_NDK_HOME")
    return exe


def frida_inject():
    if not os.path.exists(FRIDA_INJECT):
        print(f"downloading {FRIDA_URL}")
        data = lzma.decompress(urllib.request.urlopen(FRIDA_URL).read())
        os.makedirs(os.path.dirname(FRIDA_INJECT), exist_ok=True)
        with open(FRIDA_INJECT, "wb") as f:
            f.write(data)
    data = open(FRIDA_INJECT, "rb").read()
    if hashlib.sha256(data).hexdigest() != FRIDA_SHA256:
        sys.exit(f"{FRIDA_INJECT} isn't Frida's {FRIDA_VERSION} release (hash mismatch): delete it and build again")
    return data


def front_image(cc):
    """src/front.c as one flat code image for lhsight.js: (base64, offset of front_scan). Built as a shared library with
    no libc, then laid out by its loadable segments the way a loader would; refused if anything in it would need a
    relocation or an import (it runs wherever lhsight.js copies it)."""
    so = os.path.join(HERE, "build", "front.so")
    subprocess.run([cc, "--target=aarch64-linux-android29", "-O2", "-fPIC", "-ffreestanding", "-fno-stack-protector",
                    "-fvisibility=hidden", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables", "-nostdlib", "-shared",
                    "-Wl,-Bsymbolic", "-Wl,-z,defs", "-Wl,-z,max-page-size=4096", "-Wall", "-o", so,
                    os.path.join(HERE, "src", "front.c")], check=True)
    readelf = os.path.join(os.path.dirname(cc), "llvm-readelf.exe")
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
    image = bytearray(max(v + m for _, v, _, m in loads))
    for off, vaddr, filesz, _ in loads:
        image[vaddr:vaddr + filesz] = elf[off:off + filesz]
    syms = subprocess.run([readelf, "--dyn-syms", "-W", so], capture_output=True, text=True, check=True).stdout
    off = [int(f[1], 16) for f in (l.split() for l in syms.splitlines())
           if len(f) >= 8 and f[3] == "FUNC" and f[6] != "UND" and f[7] == "front_scan"]
    if len(off) != 1:
        sys.exit("front.c: no front_scan export\n" + syms)
    return base64.b64encode(bytes(image)).decode(), off[0]


def main():
    os.makedirs(os.path.join(HERE, "build"), exist_ok=True)
    os.makedirs(OUT, exist_ok=True)
    daemon = os.path.join(HERE, "build", "lhsyncd")
    subprocess.run([clang(), "--target=aarch64-linux-android29", "-O2", "-Wall", "-Wno-unused-result", "-fPIE", "-pie",
                    f'-DMODULE_VERSION="{VERSION}"', f"-I{HEADSET}", os.path.join(HEADSET, "lhsyncd.c"),
                    os.path.join(HERE, "src", "quest.c"), "-llog", "-s", "-o", daemon],
                   check=True)
    js = open(os.path.join(HERE, "src", "lhsight.js"), encoding="utf-8").read()
    c = open(os.path.join(HERE, "src", "lhsight.c"), encoding="utf-8").read()
    img, off = front_image(clang())
    js = js.replace("@CSRC@", c).replace("@DUR@", "0").replace("@FRONT_IMG@", img).replace("@FRONT_OFF@", str(off))
    prop = open(os.path.join(HERE, "module", "module.prop.in"), encoding="utf-8").read()
    prop = prop.replace("@VERSION@", VERSION).replace("@CODE@", str(CODE))
    zpath = os.path.join(OUT, f"LHSync-quest-module-{VERSION.lstrip('v')}.zip")
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        def add(name, data, mode=0o644):
            info = zipfile.ZipInfo(name, date_time=(2026, 10, 3, 0, 0, 0))
            info.external_attr = (0o100000 | mode) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, data)
        m = os.path.join(HERE, "module")
        for rel in ("META-INF/com/google/android/update-binary", "META-INF/com/google/android/updater-script",
                    "service.sh", "customize.sh", "uninstall.sh"):
            add(rel, lf(open(os.path.join(m, rel), encoding="utf-8").read()), 0o755 if rel.endswith((".sh", "binary")) else 0o644)
        add("module.prop", lf(prop))
        add("lhsight.js", lf(js))
        add("lhsyncd", open(daemon, "rb").read(), 0o755)
        add("frida-inject", frida_inject(), 0o755)
    print(f"built {zpath} ({os.path.getsize(zpath) / 1e6:.1f} MB)")
    return zpath


if __name__ == "__main__":
    sys.exit(0 if main() else 1)
