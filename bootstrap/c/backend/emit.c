#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void buf_grow(Buf *b, size_t need) {
    if (b->len + need <= b->cap) return;
    size_t nc = b->cap ? b->cap * 2 : 65536;
    while (nc < b->len + need) nc *= 2;
    b->data = (u8 *)realloc(b->data, nc);
    if (!b->data) { fprintf(stderr, "bootstrap/c: out of memory\n"); exit(1); }
    b->cap = nc;
}

void b_u8(Buf *b, u8 v)   { buf_grow(b, 1); b->data[b->len++] = v; }
void b_u16(Buf *b, u16 v) { b_u8(b, (u8)v); b_u8(b, (u8)(v >> 8)); }
void b_u32(Buf *b, u32 v) {
    buf_grow(b, 4);
    b->data[b->len++] = (u8)(v);
    b->data[b->len++] = (u8)(v >> 8);
    b->data[b->len++] = (u8)(v >> 16);
    b->data[b->len++] = (u8)(v >> 24);
}
void b_u64(Buf *b, u64 v) { b_u32(b, (u32)v); b_u32(b, (u32)(v >> 32)); }

void p_u32(Buf *b, size_t off, u32 v) {
    b->data[off + 0] = (u8)(v);
    b->data[off + 1] = (u8)(v >> 8);
    b->data[off + 2] = (u8)(v >> 16);
    b->data[off + 3] = (u8)(v >> 24);
}

size_t ro_add(Buf *ro, const char *s, size_t n) {
    size_t off = ro->len;
    buf_grow(ro, n + 1);
    memcpy(ro->data + ro->len, s, n);
    ro->len += n;
    ro->data[ro->len++] = 0;
    return off;
}

void copy_id(char dst[64], const char *src) {
    size_t n = 0;
    while (src[n] && n < 63) { dst[n] = src[n]; n++; }
    dst[n] = 0;
}

void die(const Compiler *c, const char *msg) {
    fprintf(stderr, "bootstrap/c error (line %d, tok '%s'): %s\n", c->line, c->tok_s, msg);
    exit(1);
}

void add_cfix(Compiler *c, size_t off, int fn_id) {
    if (c->ncfix == c->cap_cfix) {
        c->cap_cfix = c->cap_cfix ? c->cap_cfix * 2 : 4096;
        c->cfix = (CallFix *)realloc(c->cfix, c->cap_cfix * sizeof(CallFix));
    }
    c->cfix[c->ncfix++] = (CallFix){ off, fn_id };
}

void add_rfix(Compiler *c, size_t off, size_t ro_off, int reg) {
    if (c->nrfix == c->cap_rfix) {
        c->cap_rfix = c->cap_rfix ? c->cap_rfix * 2 : 2048;
        c->rfix = (RelFix *)realloc(c->rfix, c->cap_rfix * sizeof(RelFix));
    }
    c->rfix[c->nrfix++] = (RelFix){ off, ro_off, reg };
}

void add_bfix(Compiler *c, size_t off, size_t bss_off, int reg) {
    if (c->nbfix == c->cap_bfix) {
        c->cap_bfix = c->cap_bfix ? c->cap_bfix * 2 : 256;
        c->bfix = (RelFix *)realloc(c->bfix, c->cap_bfix * sizeof(RelFix));
    }
    c->bfix[c->nbfix++] = (RelFix){ off, bss_off, reg };
}

int find_or_add_func(Compiler *c, const char *name) {
    for (int i = 0; i < c->nfuncs; i++) {
        if (strcmp(c->funcs[i].name, name) == 0) return i;
    }
    int id = c->nfuncs++;
    copy_id(c->funcs[id].name, name);
    c->funcs[id].ret = (Type){ TY_VOID, -1 };
    c->funcs[id].code_off = 0;
    c->funcs[id].defined = 0;
    return id;
}

int arg_reg(Arch a, int i) {
    static const int xr[6] = { X_RDI, X_RSI, X_RDX, X_RCX, X_R8, X_R9 };
    if (a == ARCH_X86_64) return xr[i];
    if (a == ARCH_ARM64)  return A_X0 + i;
    return R_A0 + i;
}

void em_imm(Compiler *c, u64 v) {
    if (c->arch == ARCH_X86_64) x_mov_ri(&c->code, X_RAX, v);
    else if (c->arch == ARCH_ARM64) a_mov_imm(&c->code, A_X0, v);
    else r_li(&c->code, R_A0, (i64)v);
}

void em_push(Compiler *c) {
    if (c->arch == ARCH_X86_64) { x_alu_ri32(&c->code, 5, X_RSP, 16); x_store(&c->code, X_RSP, 0, X_RAX, 8); }
    else if (c->arch == ARCH_ARM64) { a_add_imm(&c->code, A_SP, A_SP, -16); a_str(&c->code, A_X0, A_SP, 0, 8); }
    else { r_addi(&c->code, R_SP, R_SP, -16); r_store(&c->code, R_SP, 0, R_A0, 8); }
}

void em_pop_lhs(Compiler *c) {
    if (c->arch == ARCH_X86_64) { x_load(&c->code, X_RCX, X_RSP, 0, 8); x_alu_ri32(&c->code, 0, X_RSP, 16); }
    else if (c->arch == ARCH_ARM64) { a_ldr(&c->code, A_X1, A_SP, 0, 8); a_add_imm(&c->code, A_SP, A_SP, 16); }
    else { r_load(&c->code, R_T1, R_SP, 0, 8); r_addi(&c->code, R_SP, R_SP, 16); }
}

void em_pop_to_reg(Compiler *c, int reg) {
    if (c->arch == ARCH_X86_64) { x_load(&c->code, reg, X_RSP, 0, 8); x_alu_ri32(&c->code, 0, X_RSP, 16); }
    else if (c->arch == ARCH_ARM64) { a_ldr(&c->code, reg, A_SP, 0, 8); a_add_imm(&c->code, A_SP, A_SP, 16); }
    else { r_load(&c->code, reg, R_SP, 0, 8); r_addi(&c->code, R_SP, R_SP, 16); }
}

void em_addr_fp(Compiler *c, int fp_off) {
    if (c->arch == ARCH_X86_64) x_lea(&c->code, X_RAX, X_RBP, -fp_off);
    else if (c->arch == ARCH_ARM64) a_add_imm(&c->code, A_X0, A_FP, -fp_off);
    else r_add_imm(&c->code, R_A0, R_FP, -fp_off);
}

void em_load_fp(Compiler *c, int fp_off, int sz) {
    if (c->arch == ARCH_X86_64) x_load(&c->code, X_RAX, X_RBP, -fp_off, sz);
    else if (c->arch == ARCH_ARM64) a_ldr(&c->code, A_X0, A_FP, -fp_off, sz);
    else r_load(&c->code, R_A0, R_FP, -fp_off, sz);
}

void em_store_fp(Compiler *c, int fp_off, int sz) {
    if (c->arch == ARCH_X86_64) x_store(&c->code, X_RBP, -fp_off, X_RAX, sz);
    else if (c->arch == ARCH_ARM64) a_str(&c->code, A_X0, A_FP, -fp_off, sz);
    else r_store(&c->code, R_FP, -fp_off, R_A0, sz);
}

void em_store_sec_fp(Compiler *c, int fp_off) {
    if (c->arch == ARCH_X86_64) x_store(&c->code, X_RBP, -fp_off, X_RCX, 8);
    else if (c->arch == ARCH_ARM64) a_str(&c->code, A_X1, A_FP, -fp_off, 8);
    else r_store(&c->code, R_FP, -fp_off, R_T1, 8);
}

void em_store_arg_to_fp(Compiler *c, int reg, int fp_off) {
    if (c->arch == ARCH_X86_64) x_store(&c->code, X_RBP, -fp_off, reg, 8);
    else if (c->arch == ARCH_ARM64) a_str(&c->code, reg, A_FP, -fp_off, 8);
    else r_store(&c->code, R_FP, -fp_off, reg, 8);
}

void em_load_ind(Compiler *c, i64 off, int sz) {
    if (c->arch == ARCH_X86_64) x_load(&c->code, X_RAX, X_RAX, off, sz);
    else if (c->arch == ARCH_ARM64) a_ldr(&c->code, A_X0, A_X0, off, sz);
    else r_load(&c->code, R_A0, R_A0, off, sz);
}

void em_load_sec_ind0(Compiler *c) {
    if (c->arch == ARCH_X86_64) x_load(&c->code, X_RAX, X_RCX, 0, 8);
    else if (c->arch == ARCH_ARM64) a_ldr(&c->code, A_X0, A_X1, 0, 8);
    else r_load(&c->code, R_A0, R_T1, 0, 8);
}

void em_store_lhs_ind(Compiler *c, int sz) {
    if (c->arch == ARCH_X86_64) x_store(&c->code, X_RCX, 0, X_RAX, sz);
    else if (c->arch == ARCH_ARM64) a_str(&c->code, A_X0, A_X1, 0, sz);
    else r_store(&c->code, R_T1, 0, R_A0, sz);
}

void em_add_imm_acc(Compiler *c, i64 off) {
    if (off == 0) return;
    if (c->arch == ARCH_X86_64) x_lea(&c->code, X_RAX, X_RAX, off);
    else if (c->arch == ARCH_ARM64) a_add_imm(&c->code, A_X0, A_X0, off);
    else r_add_imm(&c->code, R_A0, R_A0, off);
}

void em_lea_ro(Compiler *c, int reg, size_t ro_off) {
    if (c->arch == ARCH_X86_64) {
        x_lea_rip(&c->code, reg);
        add_rfix(c, c->code.len - 4, ro_off, reg);
    } else if (c->arch == ARCH_ARM64) {
        add_rfix(c, c->code.len, ro_off, reg);
        b_u32(&c->code, 0x90000000U | (u32)reg);
        b_u32(&c->code, 0x91000000U | ((u32)reg << 5) | (u32)reg);
    } else {
        add_rfix(c, c->code.len, ro_off, reg);
        b_u32(&c->code, r_u(0, reg, 0x17));
        r_addi(&c->code, reg, reg, 0);
    }
}

void em_lea_bss(Compiler *c, int reg, size_t bss_off) {
    if (c->arch == ARCH_X86_64) {
        x_lea_rip(&c->code, reg);
        add_bfix(c, c->code.len - 4, bss_off, reg);
    } else if (c->arch == ARCH_ARM64) {
        add_bfix(c, c->code.len, bss_off, reg);
        b_u32(&c->code, 0x90000000U | (u32)reg);
        b_u32(&c->code, 0x91000000U | ((u32)reg << 5) | (u32)reg);
    } else {
        add_bfix(c, c->code.len, bss_off, reg);
        b_u32(&c->code, r_u(0, reg, 0x17));
        r_addi(&c->code, reg, reg, 0);
    }
}

void em_call_at(Compiler *c, size_t tgt) {
    if (c->arch == ARCH_X86_64) { size_t p = x_call_ph(&c->code); x_patch32(&c->code, p, tgt); }
    else if (c->arch == ARCH_ARM64) { size_t p = a_bl_ph(&c->code); a_patch_b(&c->code, p, tgt, true); }
    else { size_t p = r_call_ph(&c->code); r_patch_call(&c->code, p, R_RA, tgt); }
}

void em_call_fn(Compiler *c, int fn_id) {
    if (c->arch == ARCH_X86_64) { size_t p = x_call_ph(&c->code); add_cfix(c, p, fn_id); }
    else if (c->arch == ARCH_ARM64) { size_t p = a_bl_ph(&c->code); add_cfix(c, p, fn_id); }
    else { size_t p = r_call_ph(&c->code); add_cfix(c, p, fn_id); }
}

size_t em_jmp_ph(Compiler *c) {
    if (c->arch == ARCH_X86_64) return x_jmp_ph(&c->code);
    if (c->arch == ARCH_ARM64)  return a_b_ph(&c->code);
    return r_jal_ph(&c->code);
}

void em_patch_jmp(Compiler *c, size_t p, size_t tgt) {
    if (c->arch == ARCH_X86_64) x_patch32(&c->code, p, tgt);
    else if (c->arch == ARCH_ARM64) a_patch_b(&c->code, p, tgt, false);
    else r_patch_jal(&c->code, p, tgt);
}

size_t em_jcond_ph(Compiler *c, bool jump_if_nz) {
    if (c->arch == ARCH_X86_64) {
        x_alu_rr(&c->code, 0x85, X_RAX, X_RAX);
        return x_jcc_ph(&c->code, jump_if_nz ? 5 : 4);
    } else if (c->arch == ARCH_ARM64) {
        b_u32(&c->code, (jump_if_nz ? 0xB4000000U : 0xB5000000U) | (2U << 5) | (u32)A_X0);
        return a_b_ph(&c->code);
    } else {
        b_u32(&c->code, r_b(jump_if_nz ? 0U : 1U, R_A0, R_ZERO, 8));
        return r_jal_ph(&c->code);
    }
}

void em_memcpy_const(Compiler *c, int nbytes) {
    for (int off = 0; off < nbytes; off += 8) {
        if (c->arch == ARCH_X86_64) {
            x_load(&c->code, X_RDX, X_RAX, off, 8);
            x_store(&c->code, X_RCX, off, X_RDX, 8);
        } else if (c->arch == ARCH_ARM64) {
            a_ldr(&c->code, A_X9, A_X0, off, 8);
            a_str(&c->code, A_X9, A_X1, off, 8);
        } else {
            r_load(&c->code, R_T0, R_A0, off, 8);
            r_store(&c->code, R_T1, off, R_T0, 8);
        }
    }
}

void em_memzero_fp(Compiler *c, int fp_off, int nbytes) {
    if (c->arch == ARCH_X86_64) {
        x_mov_ri(&c->code, X_RAX, 0);
        for (int off = 0; off < nbytes; off += 8) x_store(&c->code, X_RBP, -fp_off + off, X_RAX, 8);
    } else if (c->arch == ARCH_ARM64) {
        for (int off = 0; off < nbytes; off += 8) a_str(&c->code, A_XZR, A_FP, -fp_off + off, 8);
    } else {
        for (int off = 0; off < nbytes; off += 8) r_store(&c->code, R_FP, -fp_off + off, R_ZERO, 8);
    }
}

void em_swap_acc_sec(Compiler *c) {
    if (c->arch == ARCH_X86_64) { x_mov_rr(&c->code, X_RDX, X_RAX); x_mov_rr(&c->code, X_RAX, X_RCX); x_mov_rr(&c->code, X_RCX, X_RDX); }
    else if (c->arch == ARCH_ARM64) { a_mov_rr(&c->code, A_X9, A_X0); a_mov_rr(&c->code, A_X0, A_X1); a_mov_rr(&c->code, A_X1, A_X9); }
    else { r_mv(&c->code, R_T0, R_A0); r_mv(&c->code, R_A0, R_T1); r_mv(&c->code, R_T1, R_T0); }
}

void em_mov_acc_to_sec(Compiler *c) {
    if (c->arch == ARCH_X86_64) x_mov_rr(&c->code, X_RCX, X_RAX);
    else if (c->arch == ARCH_ARM64) a_mov_rr(&c->code, A_X1, A_X0);
    else r_mv(&c->code, R_T1, R_A0);
}

void em_mov_to_acc(Compiler *c, int reg) {
    if (c->arch == ARCH_X86_64) x_mov_rr(&c->code, X_RAX, reg);
    else if (c->arch == ARCH_ARM64) a_mov_rr(&c->code, A_X0, reg);
    else r_mv(&c->code, R_A0, reg);
}

void em_mov_from_acc(Compiler *c, int reg) {
    if (c->arch == ARCH_X86_64) x_mov_rr(&c->code, reg, X_RAX);
    else if (c->arch == ARCH_ARM64) a_mov_rr(&c->code, reg, A_X0);
    else r_mv(&c->code, reg, R_A0);
}

void em_unary(Compiler *c, TokKind op) {
    Buf *b = &c->code;
    if (c->arch == ARCH_X86_64) {
        if (op == TK_MINUS)      { x_rex(b, 1, 0, 0, X_RAX); b_u8(b, 0xF7); b_u8(b, 0xD8); }
        else if (op == TK_TILDE) { x_rex(b, 1, 0, 0, X_RAX); b_u8(b, 0xF7); b_u8(b, 0xD0); }
        else if (op == TK_BANG)  {
            x_alu_rr(b, 0x85, X_RAX, X_RAX);
            b_u8(b, 0x0F); b_u8(b, 0x94); b_u8(b, 0xC0);
            b_u8(b, 0x0F); b_u8(b, 0xB6); b_u8(b, 0xC0);
        }
    } else if (c->arch == ARCH_ARM64) {
        if (op == TK_MINUS)      a_sub_rr(b, A_X0, A_XZR, A_X0);
        else if (op == TK_TILDE) b_u32(b, 0xAA2003E0U | ((u32)A_X0 << 16) | (u32)A_X0);
        else if (op == TK_BANG)  { b_u32(b, 0xEB00001FU | ((u32)A_XZR << 16) | ((u32)A_X0 << 5)); b_u32(b, 0x9A9F07E0U | (1U << 12) | (u32)A_X0); }
    } else {
        if (op == TK_MINUS)      b_u32(b, r_r(0x20, R_A0, R_ZERO, 0, R_A0, 0x33));
        else if (op == TK_TILDE) b_u32(b, r_i(-1, R_A0, 4, R_A0, 0x13));
        else if (op == TK_BANG)  b_u32(b, r_i(1, R_A0, 3, R_A0, 0x13));
    }
}

void em_binop(Compiler *c, TokKind op, bool uns) {
    Buf *b = &c->code;
    if (c->arch == ARCH_X86_64) {
        x_mov_rr(b, X_RDX, X_RAX); x_mov_rr(b, X_RAX, X_RCX); x_mov_rr(b, X_RCX, X_RDX);
        if (op == TK_PLUS)       x_alu_rr(b, 0x01, X_RAX, X_RCX);
        else if (op == TK_MINUS) x_alu_rr(b, 0x29, X_RAX, X_RCX);
        else if (op == TK_STAR)  { x_rex(b, 1, X_RAX, 0, X_RCX); b_u8(b, 0x0F); b_u8(b, 0xAF); b_u8(b, 0xC1); }
        else if (op == TK_SLASH || op == TK_PCT) {
            if (uns) { x_mov_ri(b, X_RDX, 0); x_rex(b, 1, 0, 0, X_RCX); b_u8(b, 0xF7); b_u8(b, 0xF1); }
            else     { b_u8(b, 0x48); b_u8(b, 0x99); x_rex(b, 1, 0, 0, X_RCX); b_u8(b, 0xF7); b_u8(b, 0xF9); }
            if (op == TK_PCT) x_mov_rr(b, X_RAX, X_RDX);
        }
        else if (op == TK_AMP)   x_alu_rr(b, 0x21, X_RAX, X_RCX);
        else if (op == TK_PIPE)  x_alu_rr(b, 0x09, X_RAX, X_RCX);
        else if (op == TK_CARET) x_alu_rr(b, 0x31, X_RAX, X_RCX);
        else if (op == TK_SHL)   { x_rex(b, 1, 0, 0, X_RAX); b_u8(b, 0xD3); b_u8(b, 0xE0); }
        else if (op == TK_SHR)   { x_rex(b, 1, 0, 0, X_RAX); b_u8(b, 0xD3); b_u8(b, uns ? 0xE8 : 0xF8); }
        else {
            x_alu_rr(b, 0x39, X_RAX, X_RCX);
            u8 cc = 0x94;
            if (op == TK_NE) cc = 0x95;
            else if (op == TK_LT) cc = uns ? 0x92 : 0x9C;
            else if (op == TK_LE) cc = uns ? 0x96 : 0x9E;
            else if (op == TK_GT) cc = uns ? 0x97 : 0x9F;
            else if (op == TK_GE) cc = uns ? 0x93 : 0x9D;
            b_u8(b, 0x0F); b_u8(b, cc); b_u8(b, 0xC0);
            b_u8(b, 0x0F); b_u8(b, 0xB6); b_u8(b, 0xC0);
        }
    } else if (c->arch == ARCH_ARM64) {
        if (op == TK_PLUS)       a_add_rr(b, A_X0, A_X1, A_X0);
        else if (op == TK_MINUS) a_sub_rr(b, A_X0, A_X1, A_X0);
        else if (op == TK_STAR)  b_u32(b, 0x9B007C00U | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X0);
        else if (op == TK_SLASH) b_u32(b, (uns ? 0x9AC00800U : 0x9AC00C00U) | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X0);
        else if (op == TK_PCT) {
            b_u32(b, (uns ? 0x9AC00800U : 0x9AC00C00U) | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X9);
            b_u32(b, 0x9B008000U | ((u32)A_X0 << 16) | ((u32)A_X1 << 10) | ((u32)A_X9 << 5) | (u32)A_X0);
        }
        else if (op == TK_AMP)   b_u32(b, 0x8A000000U | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X0);
        else if (op == TK_PIPE)  b_u32(b, 0xAA000000U | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X0);
        else if (op == TK_CARET) b_u32(b, 0xCA000000U | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X0);
        else if (op == TK_SHL)   b_u32(b, 0x9AC02000U | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X0);
        else if (op == TK_SHR)   b_u32(b, (uns ? 0x9AC02400U : 0x9AC02800U) | ((u32)A_X0 << 16) | ((u32)A_X1 << 5) | (u32)A_X0);
        else {
            b_u32(b, 0xEB00001FU | ((u32)A_X0 << 16) | ((u32)A_X1 << 5));
            u32 cc = ACC_EQ;
            if (op == TK_NE) cc = ACC_NE;
            else if (op == TK_LT) cc = uns ? ACC_CC : ACC_LT;
            else if (op == TK_LE) cc = uns ? ACC_LS : ACC_LE;
            else if (op == TK_GT) cc = uns ? ACC_HI : ACC_GT;
            else if (op == TK_GE) cc = uns ? ACC_CS : ACC_GE;
            b_u32(b, 0x9A9F07E0U | (((cc ^ 1U) & 15U) << 12) | (u32)A_X0);
        }
    } else {
        if (op == TK_PLUS)       b_u32(b, r_r(0x00, R_A0, R_T1, 0, R_A0, 0x33));
        else if (op == TK_MINUS) b_u32(b, r_r(0x20, R_A0, R_T1, 0, R_A0, 0x33));
        else if (op == TK_STAR)  b_u32(b, r_r(0x01, R_A0, R_T1, 0, R_A0, 0x33));
        else if (op == TK_SLASH) b_u32(b, r_r(0x01, R_A0, R_T1, uns ? 5 : 4, R_A0, 0x33));
        else if (op == TK_PCT)   b_u32(b, r_r(0x01, R_A0, R_T1, uns ? 7 : 6, R_A0, 0x33));
        else if (op == TK_AMP)   b_u32(b, r_r(0x00, R_A0, R_T1, 7, R_A0, 0x33));
        else if (op == TK_PIPE)  b_u32(b, r_r(0x00, R_A0, R_T1, 6, R_A0, 0x33));
        else if (op == TK_CARET) b_u32(b, r_r(0x00, R_A0, R_T1, 4, R_A0, 0x33));
        else if (op == TK_SHL)   b_u32(b, r_r(0x00, R_A0, R_T1, 1, R_A0, 0x33));
        else if (op == TK_SHR)   b_u32(b, r_r(uns ? 0x00 : 0x20, R_A0, R_T1, 5, R_A0, 0x33));
        else if (op == TK_EQ) { b_u32(b, r_r(0x20, R_A0, R_T1, 0, R_A0, 0x33)); b_u32(b, r_i(1, R_A0, 3, R_A0, 0x13)); }
        else if (op == TK_NE) { b_u32(b, r_r(0x20, R_A0, R_T1, 0, R_A0, 0x33)); b_u32(b, r_r(0, R_A0, R_ZERO, 3, R_A0, 0x33)); }
        else if (op == TK_LT) b_u32(b, r_r(0, R_A0, R_T1, uns ? 3 : 2, R_A0, 0x33));
        else if (op == TK_GT) b_u32(b, r_r(0, R_T1, R_A0, uns ? 3 : 2, R_A0, 0x33));
        else if (op == TK_LE) { b_u32(b, r_r(0, R_T1, R_A0, uns ? 3 : 2, R_A0, 0x33)); b_u32(b, r_i(1, R_A0, 4, R_A0, 0x13)); }
        else if (op == TK_GE) { b_u32(b, r_r(0, R_A0, R_T1, uns ? 3 : 2, R_A0, 0x33)); b_u32(b, r_i(1, R_A0, 4, R_A0, 0x13)); }
    }
}

void em_mask_u8(Compiler *c) {
    if (c->arch == ARCH_X86_64) { b_u8(&c->code, 0x0F); b_u8(&c->code, 0xB6); b_u8(&c->code, 0xC0); }
    else if (c->arch == ARCH_ARM64) b_u32(&c->code, 0xD3401C00U | ((u32)A_X0 << 5) | (u32)A_X0);
    else b_u32(&c->code, r_i(255, R_A0, 7, R_A0, 0x13));
}

size_t em_prologue(Compiler *c) {
    Buf *b = &c->code;
    if (c->arch == ARCH_X86_64) {
        x_push(b, X_RBP); x_mov_rr(b, X_RBP, X_RSP);
        size_t p = b->len; x_alu_ri32(b, 5, X_RSP, 0); return p;
    } else if (c->arch == ARCH_ARM64) {
        a_stp_pre(b, A_FP, A_LR); a_mov_rr(b, A_FP, A_SP);
        size_t p = b->len;
        b_u32(b, 0xD2800000U | (u32)A_X12);
        b_u32(b, 0xF2A00000U | (u32)A_X12);
        b_u32(b, 0xCB206000U | ((u32)A_X12 << 16) | (31U << 5) | 31U);
        return p;
    } else {
        r_addi(b, R_SP, R_SP, -16); r_store(b, R_SP, 8, R_RA, 8); r_store(b, R_SP, 0, R_FP, 8);
        r_mv(b, R_FP, R_SP);
        size_t p = b->len;
        b_u32(b, r_u(0, R_T2, 0x37)); r_addi(b, R_T2, R_T2, 0);
        b_u32(b, r_r(0x20, R_T2, R_SP, 0, R_SP, 0x33));
        return p;
    }
}

void em_patch_prologue(Compiler *c, size_t p, int frame_sz) {
    frame_sz = (frame_sz + 15) & ~15;
    if (c->arch == ARCH_X86_64) {
        p_u32(&c->code, p + 3, (u32)frame_sz);
    } else if (c->arch == ARCH_ARM64) {
        p_u32(&c->code, p,     0xD2800000U | (((u32)frame_sz & 0xFFFFU) << 5) | (u32)A_X12);
        p_u32(&c->code, p + 4, 0xF2A00000U | ((((u32)frame_sz >> 16) & 0xFFFFU) << 5) | (u32)A_X12);
    } else {
        i64 lo = frame_sz & 4095; if (lo >= 2048) lo -= 4096;
        p_u32(&c->code, p,     r_u(frame_sz - lo, R_T2, 0x37));
        p_u32(&c->code, p + 4, r_i(lo, R_T2, 0, R_T2, 0x13));
    }
}

void em_epilogue(Compiler *c) {
    Buf *b = &c->code;
    if (c->arch == ARCH_X86_64) {
        x_mov_rr(b, X_RSP, X_RBP); x_pop(b, X_RBP); b_u8(b, 0xC3);
    } else if (c->arch == ARCH_ARM64) {
        a_mov_rr(b, A_SP, A_FP); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);
    } else {
        r_mv(b, R_SP, R_FP); r_load(b, R_RA, R_SP, 8, 8); r_load(b, R_FP, R_SP, 0, 8);
        r_addi(b, R_SP, R_SP, 16); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));
    }
}

void emit_runtime(Compiler *c) {
    b_u8(&c->ro, 0);
    c->ro_nl        = ro_add(&c->ro, "\n", 1);
    c->ro_sp        = ro_add(&c->ro, " ", 1);
    size_t ro_minus = ro_add(&c->ro, "-", 1);
    size_t ro_true  = ro_add(&c->ro, "true", 4);
    size_t ro_false = ro_add(&c->ro, "false", 5);
    size_t ro_panic = ro_add(&c->ro, "PANIC: runtime trap\n", 20);

    if (c->arch == ARCH_X86_64) emit_runtime_x64(c, ro_minus, ro_true, ro_false, ro_panic);
    else if (c->arch == ARCH_ARM64) emit_runtime_arm64(c, ro_minus, ro_true, ro_false, ro_panic);
    else emit_runtime_rv64(c, ro_minus, ro_true, ro_false, ro_panic);

    em_call_fn(c, find_or_add_func(c, "main"));
    em_imm(c, 0);
    em_mov_from_acc(c, arg_reg(c->arch, 0));
    em_call_at(c, c->rt_exit);
}
