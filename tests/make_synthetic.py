#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a tiny synthetic Vita executable for tests. Contains no game code.

module_start:
    r0 = 7; r0 = SceDcTest::triple(r0)      -> 21 (bound to native code)
    r4 = r0; r0 = 5; SceDcTest::missing(r0) -> 0  (logged stub)
    r0 += *(*DATA)        (DATA word patched by an Abs32 var reloc)
    r0 += *(movw/movt)    (instruction pair patched by MOVW/MOVT relocs)
    return                                   -> 21 + 100 + 100 = 221
SceDcTest::value (NID 0x33333333) is a variable import worth 100.

Writes fixed-address ELF/SELF and a relocatable SELF (zlib segments).
"""
import struct
import sys
import zlib

BASE = 0x81000000
DATA = 0x81010000


def arm_bl(src, dst):
    off = (dst - (src + 8)) >> 2
    return 0xEB000000 | (off & 0xFFFFFF)


def build(relocatable=False):
    code = bytearray()

    def emit(word):
        code.extend(struct.pack("<I", word))

    # module_start at offset 0
    emit(0xE92D4010)            # push {r4, lr}
    emit(0xE3A00007)            # mov r0, #7
    bl1 = len(code); emit(0)    # bl stub0
    emit(0xE1A04000)            # mov r4, r0
    emit(0xE3A00005)            # mov r0, #5
    bl2 = len(code); emit(0)    # bl stub1
    emit(0xE0800004)            # add r0, r0, r4
    emit(0xE3001000 | (DATA & 0xFFF) | ((DATA >> 12 & 0xF) << 16))          # movw r1, #DATA lo
    emit(0xE3401000 | (DATA >> 16 & 0xFFF) | ((DATA >> 28 & 0xF) << 16))    # movt r1, #DATA hi
    emit(0xE5911000)            # ldr r1, [r1]
    emit(0xE5911000)            # ldr r1, [r1]
    emit(0xE0800001)            # add r0, r0, r1
    movw = len(code); emit(0xE3002000)  # movw r2, #0 (relocated)
    emit(0xE3402000)            # movt r2, #0 (relocated)
    emit(0xE5922000)            # ldr r2, [r2]
    emit(0xE0800002)            # add r0, r0, r2
    emit(0xE8BD8010)            # pop {r4, pc}
    while len(code) % 16:
        code.extend(b"\0")
    stub0 = len(code)
    for w in (0xE3E00000, 0xE12FFF1E, 0xE1A00000):  # vitasdk placeholder stub
        emit(w)
    emit(0)
    stub1 = len(code)
    for w in (0xE3E00000, 0xE12FFF1E, 0xE1A00000):
        emit(w)
    emit(0)
    struct.pack_into("<I", code, bl1, arm_bl(BASE + bl1, BASE + stub0))
    struct.pack_into("<I", code, bl2, arm_bl(BASE + bl2, BASE + stub1))

    libname = len(code); code.extend(b"SceDcTest\0\0\0")
    nids = len(code); code.extend(struct.pack("<II", 0x11111111, 0x22222222))
    ents = len(code); code.extend(struct.pack("<II", BASE + stub0, BASE + stub1))
    # Variable reference table: header (size incl. header << 4), then a
    # format-1 Abs32 entry for the DATA word (segment 1, offset 0) and
    # format-2 MOVW/MOVT entries for the instruction pair (segment 0).
    vref = len(code)
    code.extend(struct.pack("<I", (4 + 8 + 12 + 12) << 4))
    code.extend(struct.pack("<II", 1 | (1 << 4) | (2 << 8), 0))
    code.extend(struct.pack("<III", 2 | (0 << 4) | (43 << 8), movw, 0))
    code.extend(struct.pack("<III", 2 | (0 << 4) | (44 << 8), movw + 4, 0))
    vnids = len(code); code.extend(struct.pack("<I", 0x33333333))
    vents = len(code); code.extend(struct.pack("<I", BASE + vref))
    imp = len(code)
    code.extend(struct.pack("<6HI9I", 0x34, 1, 0, 2, 1, 0, 0, 0xDC7E5700,
                            BASE + libname, 0, BASE + nids, BASE + ents,
                            BASE + vnids, BASE + vents, 0, 0))
    imp_end = len(code)
    mi = len(code)
    name = b"DcSynthetic".ljust(27, b"\0")
    code.extend(struct.pack("<HH", 0, 1) + name + b"\0")
    code.extend(struct.pack("<15I", 0, 0, 0, imp, imp_end, 0, 0, 0, 0,
                            0, 0xFFFFFFFF, 0, 0, 0, 0))
    data = bytearray(b"\0" * 16)

    # The relocatable fixture keeps an import-table pointer and a stub
    # pointer at zero until the executable relocations have been applied.
    rela = b""
    if relocatable:
        struct.pack_into("<I", code, imp + 20, 0)
        struct.pack_into("<I", code, ents, 0)
        rela = struct.pack("<III", 2 << 8, libname, imp + 20)
        rela += struct.pack("<II", 1 | (2 << 8) | ((ents & 0xFFF) << 20),
                            (ents >> 12) | (stub0 << 10))

    # ELF: header, program headers, then segments.
    phoff = 52
    seg0_off = 0x100
    seg1_off = seg0_off + len(code)
    ehdr = struct.pack("<16sHHIIIIIHHHHHH",
                       b"\x7fELF\x01\x01\x01" + b"\0" * 9,
                       0xFE04 if relocatable else 0xFE00, 40, 1, mi, phoff,
                       0, 0x05000000, 52, 32, 3 if relocatable else 2,
                       40, 0, 0)
    ph0 = struct.pack("<8I", 1, seg0_off, BASE, 0, len(code), len(code), 5, 16)
    ph1 = struct.pack("<8I", 1, seg1_off, DATA, 0, len(data), 0x1000, 6, 16)
    ph = ph0 + ph1
    if relocatable:
        ph += struct.pack("<8I", 0x60000000, seg1_off + len(data),
                          0, 0, len(rela), 0, 0, 16)
    elf = bytearray(ehdr + ph)
    elf.extend(b"\0" * (seg0_off - len(elf)))
    elf.extend(code)
    elf.extend(data)
    elf.extend(rela)

    # SELF wrapper with compressed, unencrypted segments.
    c0, c1 = zlib.compress(bytes(code)), zlib.compress(bytes(data))
    hdr = bytearray(0x1000)
    struct.pack_into("<IIHHIQ", hdr, 0, 0x00454353, 3, 0xC0, 1, 0x600, 0x1000)
    struct.pack_into("<Q", hdr, 0x40, 0xA0)  # elf header offset
    struct.pack_into("<Q", hdr, 0x48, 0xE0)  # phdr offset
    struct.pack_into("<Q", hdr, 0x58, 0x140) # segment info offset
    hdr[0xA0:0xA0 + 52] = ehdr
    hdr[0xE0:0xE0 + len(ph)] = ph
    struct.pack_into("<QQQQ", hdr, 0x140, 0x1000, len(c0), 2, 2)
    struct.pack_into("<QQQQ", hdr, 0x160, 0x1000 + len(c0), len(c1), 2, 2)
    self_ = bytes(hdr) + c0 + c1
    if relocatable:
        c2 = zlib.compress(rela)
        struct.pack_into("<QQQQ", hdr, 0x180, len(self_), len(c2), 2, 2)
        self_ = bytes(hdr) + c0 + c1 + c2
    return bytes(elf), self_


def main():
    out = sys.argv[1]
    elf, self_ = build()
    open(out + ".elf", "wb").write(elf)
    open(out + ".self", "wb").write(self_)
    _, rel_self = build(relocatable=True)
    open(out + ".rel.self", "wb").write(rel_self)


if __name__ == "__main__":
    main()
