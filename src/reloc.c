/* SPDX-License-Identifier: GPL-3.0-or-later
 * The entry formats and relocation codes follow
 * Vita3K's kernel/src/relocation.cpp (GPL-2.0-or-later, Vita3K team), which
 * in turn follows vita-toolchain's sce-elf.h.
 */
#include "reloc.h"

#include <stdio.h>
#include <string.h>

enum {
    R_NONE = 0,
    R_ABS32 = 2,
    R_REL32 = 3,
    R_TARGET1 = 38,
    R_V4BX = 40,
    R_TARGET2 = 41,
    R_PREL31 = 42,
    R_MOVW_ABS_NC = 43,
    R_MOVT_ABS = 44,
    R_THM_MOVW_ABS_NC = 47,
    R_THM_MOVT_ABS = 48,
};

static uint32_t rd(uint32_t a)
{
    uint32_t v;
    memcpy(&v, (const void *)(uintptr_t)a, 4);
    return v;
}

static uint32_t read_word(const void *data)
{
    uint32_t value;
    memcpy(&value, data, sizeof(value));
    return value;
}

static void write_word(void *data, uint32_t value)
{
    memcpy(data, &value, sizeof(value));
}

static void arm_mov_abs(void *data, uint16_t v)
{
    uint32_t insn = read_word(data) & ~0x000F0FFFu;
    write_word(data, insn | (v & 0xFFFu) | ((uint32_t)(v >> 12) << 16));
}

/* Thumb-2 MOVW/MOVT: halfword 0 holds i (bit 10) and imm4 (bits 0-3);
 * halfword 1 holds imm3 (bits 12-14) and imm8 (bits 0-7). */
static void thumb_mov_abs(void *data, uint16_t v)
{
    uint16_t hw[2];
    memcpy(hw, data, sizeof(hw));
    hw[0] = (uint16_t)((hw[0] & ~0x040Fu) | ((v >> 12) & 0xF) | (((v >> 11) & 1) << 10));
    hw[1] = (uint16_t)((hw[1] & ~0x70FFu) | (v & 0xFF) | (((v >> 8) & 7) << 12));
    memcpy(data, hw, sizeof(hw));
}

static int apply(uint32_t code, void *data, uint32_t p, uint32_t s, uint32_t a)
{
    switch (code) {
    case R_NONE:
    case R_V4BX:
        return 0;
    case R_ABS32:
    case R_TARGET1:
        write_word(data, s + a);
        return 0;
    case R_REL32:
    case R_TARGET2:
        write_word(data, s + a - p);
        return 0;
    case R_PREL31:
        write_word(data, (s + a - p) & 0x7FFFFFFFu);
        return 0;
    case R_MOVW_ABS_NC:
        arm_mov_abs(data, (uint16_t)(s + a));
        return 0;
    case R_MOVT_ABS:
        arm_mov_abs(data, (uint16_t)((s + a) >> 16));
        return 0;
    case R_THM_MOVW_ABS_NC:
        thumb_mov_abs(data, (uint16_t)(s + a));
        return 0;
    case R_THM_MOVT_ABS:
        thumb_mov_abs(data, (uint16_t)((s + a) >> 16));
        return 0;
    }
    return -1;
}

static int apply_executable(VitaSegment *target, uint32_t offset, uint32_t code,
                            uint32_t symbol, uint32_t addend)
{
    if (offset > target->filesz || target->filesz - offset < 4)
        return -1;
    return apply(code, target->data + offset, target->vaddr + offset,
                 symbol, addend);
}

int vita_reloc_executable(VitaModule *m, char *err, size_t errlen)
{
    for (uint32_t i = 0; i < m->num_segments; i++) {
        const VitaSegment *table = &m->segments[i];
        if (table->type != VITA_PT_SCE_RELA)
            continue;
        for (uint32_t pos = 0; pos < table->filesz;) {
            unsigned remaining = table->filesz - pos;
            if (remaining < 8) {
                snprintf(err, errlen, "truncated relocation in segment %u at %#x", i, pos);
                return -1;
            }
            const uint8_t *entry = table->data + pos;
            uint32_t header = read_word(entry);
            uint32_t format = header & 15;
            uint32_t sym = (header >> 4) & 15;
            uint32_t target = (header >> 16) & 15;
            uint32_t code = (header >> 8) & 255;
            if (format > 1 || (format == 0 && remaining < 12) ||
                target >= m->num_segments || m->segments[target].type != VITA_PT_LOAD ||
                (sym != 15 && (sym >= m->num_segments ||
                               m->segments[sym].type != VITA_PT_LOAD))) {
                snprintf(err, errlen, "invalid relocation format %u or segment in segment %u at %#x",
                         format, i, pos);
                return -1;
            }
            uint32_t symbol = sym == 15 ? 0 : m->segments[sym].vaddr;
            uint32_t addend = read_word(entry + 4);
            uint32_t offset, second = 0;
            if (format == 0) {
                offset = read_word(entry + 8);
                second = (header >> 20) & 255;
            } else {
                offset = (header >> 20) | ((addend & 1023) << 12);
                addend >>= 10;
            }
            uint32_t distance = (header >> 28) * 2;
            VitaSegment *dest = &m->segments[target];
            if (apply_executable(dest, offset, code, symbol, addend) ||
                (second && (distance > dest->filesz - offset ||
                 apply_executable(dest, offset + distance, second, symbol, addend)))) {
                snprintf(err, errlen, "unsupported or out-of-range relocation %u/%u in segment %u at %#x",
                         code, second, i, pos);
                return -1;
            }
            m->num_relocations += 1 + (second != 0);
            pos += format == 0 ? 12 : 8;
        }
    }
    return 0;
}

int vita_reloc_var_import(const VitaModule *m, uint32_t table, uint32_t symval,
                          char *err, unsigned errlen)
{
    uint32_t hdr = rd(table);
    uint32_t size = (hdr >> 4) & 0xFFFFFFu; /* includes the header */
    uint32_t pos = table + 4, end = table + (size > 4 ? size : 4);
    int patched = 0;
    while (pos < end) {
        uint32_t w0 = rd(pos);
        uint32_t fmt = w0 & 0xF, seg = (w0 >> 4) & 0xF, code = (w0 >> 8) & 0xFF;
        uint32_t offset, addend, len;
        if (fmt == 1) { /* 8 bytes: addend in the top 16 bits of word 0 */
            offset = rd(pos + 4);
            addend = w0 >> 16;
            len = 8;
        } else if (fmt == 2) { /* 12 bytes: offset, addend */
            offset = rd(pos + 4);
            addend = rd(pos + 8);
            len = 12;
        } else {
            snprintf(err, errlen, "var reference table %#x: format %u", table, fmt);
            return -1;
        }
        if (seg >= m->num_segments || offset >= m->segments[seg].memsz) {
            snprintf(err, errlen, "var reference table %#x: bad segment %u offset %#x",
                     table, seg, offset);
            return -1;
        }
        uint32_t p = m->segments[seg].vaddr + offset;
        if (apply(code, (void *)(uintptr_t)p, p, symval, addend)) {
            snprintf(err, errlen, "var reference table %#x: relocation code %u", table, code);
            return -1;
        }
        patched++;
        pos += len;
    }
    return patched;
}
