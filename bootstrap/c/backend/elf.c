#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static size_t align_up(size_t v, size_t a) { return (v + a - 1) & ~(a - 1); }

void patch_all_and_write_elf(Compiler *c, const char *out_path) {
    for (size_t i = 0; i < c->ncfix; i++) {
        int fid = c->cfix[i].fn_id;
        if (!c->funcs[fid].defined) {
            fprintf(stderr, "bootstrap/c: undefined function '%s'\n", c->funcs[fid].name);
            exit(1);
        }
        size_t tgt = (size_t)c->funcs[fid].code_off;
        if (c->arch == ARCH_X86_64) x_patch32(&c->code, c->cfix[i].patch_off, tgt);
        else if (c->arch == ARCH_ARM64) a_patch_b(&c->code, c->cfix[i].patch_off, tgt, true);
        else r_patch_call(&c->code, c->cfix[i].patch_off, R_RA, tgt);
    }

    const u64 load_addr = 0x400000ULL;
    const size_t code_off = 240;
    size_t code_end = code_off + c->code.len;
    size_t ro_off   = align_up(code_end, 4096);
    size_t ro_end   = ro_off + c->ro.len;
    size_t bss_off  = align_up(ro_end, 4096);

    for (size_t k = 0; k < 2; k++) {
        RelFix *arr = (k == 0) ? c->rfix : c->bfix;
        size_t  cnt = (k == 0) ? c->nrfix : c->nbfix;
        size_t  seg = (k == 0) ? ro_off : bss_off;
        for (size_t i = 0; i < cnt; i++) {
            size_t poff = arr[i].patch_off;
            size_t tgt  = seg + arr[i].target_off;
            int    reg  = arr[i].reg;
            if (c->arch == ARCH_X86_64) {
                p_u32(&c->code, poff, (u32)(int32_t)((i64)tgt - (i64)(code_off + poff + 4)));
            } else if (c->arch == ARCH_ARM64) {
                i64 pc_pg  = (i64)(code_off + poff) & -4096LL;
                i64 tgt_pg = (i64)tgt & -4096LL;
                i64 pdelta = (tgt_pg - pc_pg) >> 12;
                p_u32(&c->code, poff,     0x90000000U | (((u32)pdelta & 3U) << 29) | ((((u32)pdelta >> 2) & 0x7FFFFU) << 5) | (u32)reg);
                p_u32(&c->code, poff + 4, 0x91000000U | (((u32)tgt & 4095U) << 10) | ((u32)reg << 5) | (u32)reg);
            } else {
                i64 delta = (i64)tgt - (i64)(code_off + poff);
                i64 lo = delta & 4095; if (lo >= 2048) lo -= 4096;
                p_u32(&c->code, poff,     r_u(delta - lo, reg, 0x17));
                p_u32(&c->code, poff + 4, r_i(lo, reg, 0, reg, 0x13));
            }
        }
    }

    u16 machine = (c->arch == ARCH_X86_64) ? 62 : (c->arch == ARCH_ARM64 ? 183 : 243);
    u32 e_flags = (c->arch == ARCH_RV64) ? 4U : 0U;

    Buf elf = { 0 };
    buf_grow(&elf, ro_end);
    memset(elf.data, 0, ro_end);
    elf.len = 0;

    b_u8(&elf, 0x7F); b_u8(&elf, 'E'); b_u8(&elf, 'L'); b_u8(&elf, 'F');
    b_u8(&elf, 2); b_u8(&elf, 1); b_u8(&elf, 1); b_u8(&elf, 0);
    b_u64(&elf, 0);
    b_u16(&elf, 2); b_u16(&elf, machine); b_u32(&elf, 1);
    b_u64(&elf, load_addr + code_off + c->rt_start);
    b_u64(&elf, 64); b_u64(&elf, 0); b_u32(&elf, e_flags);
    b_u16(&elf, 64); b_u16(&elf, 56); b_u16(&elf, 3);
    b_u16(&elf, 0); b_u16(&elf, 0); b_u16(&elf, 0);

    b_u32(&elf, 1); b_u32(&elf, 5); b_u64(&elf, 0);
    b_u64(&elf, load_addr); b_u64(&elf, load_addr);
    b_u64(&elf, code_end); b_u64(&elf, code_end); b_u64(&elf, 4096);

    b_u32(&elf, 1); b_u32(&elf, 4); b_u64(&elf, ro_off);
    b_u64(&elf, load_addr + ro_off); b_u64(&elf, load_addr + ro_off);
    b_u64(&elf, c->ro.len); b_u64(&elf, c->ro.len); b_u64(&elf, 4096);

    b_u32(&elf, 1); b_u32(&elf, 6); b_u64(&elf, 0);
    b_u64(&elf, load_addr + bss_off); b_u64(&elf, load_addr + bss_off);
    b_u64(&elf, 0); b_u64(&elf, 4096); b_u64(&elf, 4096);

    memcpy(elf.data + code_off, c->code.data, c->code.len);
    memcpy(elf.data + ro_off,   c->ro.data,   c->ro.len);
    elf.len = ro_end;

    FILE *f = fopen(out_path, "wb");
    if (!f || fwrite(elf.data, 1, elf.len, f) != elf.len) {
        fprintf(stderr, "bootstrap/c: failed to write '%s'\n", out_path);
        exit(1);
    }
    fclose(f);
    chmod(out_path, 0755);
    free(elf.data);
}
