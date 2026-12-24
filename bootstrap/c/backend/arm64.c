#include "common.h"

void a_mov_rr(Buf *b, int d, int s) {
    if (d == s) return;
    if (d == A_SP || s == A_SP) b_u32(b, 0x91000000U | ((u32)s << 5) | (u32)d);
    else                        b_u32(b, 0xAA0003E0U | ((u32)s << 16) | (u32)d);
}

void a_mov_imm(Buf *b, int d, u64 v) {
    b_u32(b, 0xD2800000U | ((u32)(v & 0xFFFFU) << 5) | (u32)d);
    if ((v >> 16) & 0xFFFFU) b_u32(b, 0xF2A00000U | ((u32)((v >> 16) & 0xFFFFU) << 5) | (u32)d);
    if ((v >> 32) & 0xFFFFU) b_u32(b, 0xF2C00000U | ((u32)((v >> 32) & 0xFFFFU) << 5) | (u32)d);
    if ((v >> 48) & 0xFFFFU) b_u32(b, 0xF2E00000U | ((u32)((v >> 48) & 0xFFFFU) << 5) | (u32)d);
}

void a_add_rr(Buf *b, int d, int n, int m) { b_u32(b, 0x8B000000U | ((u32)m << 16) | ((u32)n << 5) | (u32)d); }
void a_sub_rr(Buf *b, int d, int n, int m) { b_u32(b, 0xCB000000U | ((u32)m << 16) | ((u32)n << 5) | (u32)d); }

void a_add_imm(Buf *b, int d, int n, i64 imm) {
    if (imm == 0) { a_mov_rr(b, d, n); return; }
    if (imm > 0 && imm < 4096)       b_u32(b, 0x91000000U | ((u32)imm << 10) | ((u32)n << 5) | (u32)d);
    else if (imm < 0 && -imm < 4096) b_u32(b, 0xD1000000U | ((u32)(-imm) << 10) | ((u32)n << 5) | (u32)d);
    else {
        a_mov_imm(b, A_X12, (u64)imm);
        if (d == A_SP || n == A_SP) b_u32(b, 0x8B206000U | ((u32)A_X12 << 16) | ((u32)n << 5) | (u32)d);
        else                        a_add_rr(b, d, n, A_X12);
    }
}

void a_ldr(Buf *b, int rt, int rn, i64 off, int sz) {
    int base = rn; i64 d = off;
    if (d < 0 || d > 4095 * sz || (d & (sz - 1))) { a_add_imm(b, A_X11, rn, d); base = A_X11; d = 0; }
    u32 imm12 = (u32)(d / sz) & 4095U;
    b_u32(b, (sz == 1 ? 0x39400000U : 0xF9400000U) | (imm12 << 10) | ((u32)base << 5) | (u32)rt);
}

void a_str(Buf *b, int rt, int rn, i64 off, int sz) {
    int base = rn; i64 d = off;
    if (d < 0 || d > 4095 * sz || (d & (sz - 1))) { a_add_imm(b, A_X11, rn, d); base = A_X11; d = 0; }
    u32 imm12 = (u32)(d / sz) & 4095U;
    b_u32(b, (sz == 1 ? 0x39000000U : 0xF9000000U) | (imm12 << 10) | ((u32)base << 5) | (u32)rt);
}

void a_stp_pre(Buf *b, int r1, int r2)  { b_u32(b, 0xA9BF0000U | ((u32)r2 << 10) | (31U << 5) | (u32)r1); }
void a_ldp_post(Buf *b, int r1, int r2) { b_u32(b, 0xA8C10000U | ((u32)r2 << 10) | (31U << 5) | (u32)r1); }
void a_svc(Buf *b, u64 nr) { a_mov_imm(b, A_X8, nr); b_u32(b, 0xD4000001U); }

size_t a_b_ph(Buf *b)  { size_t p = b->len; b_u32(b, 0x14000000U); return p; }
size_t a_bl_ph(Buf *b) { size_t p = b->len; b_u32(b, 0x94000000U); return p; }

void a_patch_b(Buf *b, size_t p, size_t tgt, bool is_bl) {
    int32_t rel = (int32_t)((i64)tgt - (i64)p) >> 2;
    p_u32(b, p, (is_bl ? 0x94000000U : 0x14000000U) | ((u32)rel & 0x03FFFFFFU));
}

size_t a_cbz_ph(Buf *b, int rt, bool nz) { size_t p = b->len; b_u32(b, (nz ? 0xB5000000U : 0xB4000000U) | (u32)rt); return p; }

void a_patch_cbz(Buf *b, size_t p, size_t tgt, int rt, bool nz) {
    int32_t rel = (int32_t)((i64)tgt - (i64)p) >> 2;
    p_u32(b, p, (nz ? 0xB5000000U : 0xB4000000U) | (((u32)rel & 0x7FFFFU) << 5) | (u32)rt);
}

size_t a_bcc_ph(Buf *b, int cc) { size_t p = b->len; b_u32(b, 0x54000000U | (u32)cc); return p; }

void a_patch_bcc(Buf *b, size_t p, size_t tgt, int cc) {
    int32_t rel = (int32_t)((i64)tgt - (i64)p) >> 2;
    p_u32(b, p, 0x54000000U | (((u32)rel & 0x7FFFFU) << 5) | (u32)cc);
}

void emit_runtime_arm64(Compiler *c, size_t ro_minus, size_t ro_true, size_t ro_false, size_t ro_panic) {
    Buf *b = &c->code;

    c->rt_exit = b->len;
    a_svc(b, 93); b_u32(b, 0xD65F03C0U);

    c->rt_write = b->len;
    a_mov_rr(b, A_X2, A_X1); a_mov_rr(b, A_X1, A_X0); a_mov_imm(b, A_X0, 1); a_svc(b, 64); b_u32(b, 0xD65F03C0U);

    c->rt_panic = b->len;
    em_lea_ro(c, A_X1, ro_panic); a_mov_imm(b, A_X2, 20); a_mov_imm(b, A_X0, 2); a_svc(b, 64);
    a_mov_imm(b, A_X0, 1); a_patch_b(b, a_b_ph(b), c->rt_exit, false);

    c->rt_print_u64 = b->len;
    a_stp_pre(b, A_FP, A_LR); a_add_imm(b, A_SP, A_SP, -32);
    a_add_imm(b, A_X1, A_SP, 32); a_mov_imm(b, A_X2, 10);
    size_t lp = b->len;
    b_u32(b, 0x9AC00800U | ((u32)A_X2 << 16) | ((u32)A_X0 << 5) | (u32)A_X3);
    b_u32(b, 0x9B008000U | ((u32)A_X2 << 16) | ((u32)A_X0 << 10) | ((u32)A_X3 << 5) | (u32)A_X4);
    a_add_imm(b, A_X4, A_X4, 48); a_add_imm(b, A_X1, A_X1, -1); a_str(b, A_X4, A_X1, 0, 1);
    a_mov_rr(b, A_X0, A_X3); a_patch_cbz(b, a_cbz_ph(b, A_X0, true), lp, A_X0, true);
    a_mov_rr(b, A_X0, A_X1); a_add_imm(b, A_X2, A_SP, 32); a_sub_rr(b, A_X1, A_X2, A_X0);
    em_call_at(c, c->rt_write);
    a_add_imm(b, A_SP, A_SP, 32); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);

    c->rt_print_i64 = b->len;
    a_stp_pre(b, A_FP, A_LR); a_stp_pre(b, A_X19, A_X20); a_mov_rr(b, A_X19, A_X0);
    b_u32(b, 0xEB00001FU | ((u32)A_XZR << 16) | ((u32)A_X19 << 5));
    size_t pge = a_bcc_ph(b, ACC_GE);
    em_lea_ro(c, A_X0, ro_minus); a_mov_imm(b, A_X1, 1); em_call_at(c, c->rt_write);
    a_sub_rr(b, A_X19, A_XZR, A_X19); a_patch_bcc(b, pge, b->len, ACC_GE);
    a_mov_rr(b, A_X0, A_X19); em_call_at(c, c->rt_print_u64);
    a_ldp_post(b, A_X19, A_X20); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);

    c->rt_print_bool = b->len;
    size_t bf = a_cbz_ph(b, A_X0, false);
    em_lea_ro(c, A_X0, ro_true); a_mov_imm(b, A_X1, 4); a_patch_b(b, a_b_ph(b), c->rt_write, false);
    a_patch_cbz(b, bf, b->len, A_X0, false);
    em_lea_ro(c, A_X0, ro_false); a_mov_imm(b, A_X1, 5); a_patch_b(b, a_b_ph(b), c->rt_write, false);

    c->rt_str_eq = b->len;
    a_ldr(b, A_X9, A_X0, 8, 8); a_ldr(b, A_X10, A_X1, 8, 8);
    b_u32(b, 0xEB00001FU | ((u32)A_X10 << 16) | ((u32)A_X9 << 5)); size_t sne = a_bcc_ph(b, ACC_NE);
    a_ldr(b, A_X10, A_X0, 0, 8); a_ldr(b, A_X13, A_X1, 0, 8);
    size_t slp = b->len; size_t syes = a_cbz_ph(b, A_X9, false);
    a_ldr(b, A_X14, A_X10, 0, 1); a_ldr(b, A_X15, A_X13, 0, 1);
    b_u32(b, 0xEB00001FU | ((u32)A_X15 << 16) | ((u32)A_X14 << 5)); size_t sno = a_bcc_ph(b, ACC_NE);
    a_add_imm(b, A_X10, A_X10, 1); a_add_imm(b, A_X13, A_X13, 1); a_add_imm(b, A_X9, A_X9, -1);
    a_patch_b(b, a_b_ph(b), slp, false);
    a_patch_cbz(b, syes, b->len, A_X9, false); a_mov_imm(b, A_X0, 1); b_u32(b, 0xD65F03C0U);
    a_patch_bcc(b, sne, b->len, ACC_NE); a_patch_bcc(b, sno, b->len, ACC_NE); a_mov_imm(b, A_X0, 0); b_u32(b, 0xD65F03C0U);

    c->rt_arena_alloc = b->len;
    b_u32(b, 0x9B007C00U | ((u32)A_X3 << 16) | ((u32)A_X2 << 5) | (u32)A_X9);
    a_ldr(b, A_X10, A_X1, 8, 8); a_add_imm(b, A_X10, A_X10, 7); a_mov_imm(b, A_X13, (u64)-8);
    b_u32(b, 0x8A000000U | ((u32)A_X13 << 16) | ((u32)A_X10 << 5) | (u32)A_X10);
    a_add_rr(b, A_X14, A_X10, A_X9); a_ldr(b, A_X15, A_X1, 16, 8);
    b_u32(b, 0xEB00001FU | ((u32)A_X15 << 16) | ((u32)A_X14 << 5)); size_t aok = a_bcc_ph(b, ACC_LS);
    a_patch_b(b, a_b_ph(b), c->rt_panic, false); a_patch_bcc(b, aok, b->len, ACC_LS);
    a_str(b, A_X14, A_X1, 8, 8); a_ldr(b, A_X13, A_X1, 0, 8); a_add_rr(b, A_X13, A_X13, A_X10);
    a_str(b, A_X13, A_X0, 0, 8); a_str(b, A_X2, A_X0, 8, 8);
    size_t z8 = b->len; a_mov_imm(b, A_X14, 8); b_u32(b, 0xEB00001FU | ((u32)A_X14 << 16) | ((u32)A_X9 << 5));
    size_t z8d = a_bcc_ph(b, ACC_CC); a_str(b, A_XZR, A_X13, 0, 8); a_add_imm(b, A_X13, A_X13, 8); a_add_imm(b, A_X9, A_X9, -8);
    a_patch_b(b, a_b_ph(b), z8, false); a_patch_bcc(b, z8d, b->len, ACC_CC);
    size_t z1 = b->len; size_t z1d = a_cbz_ph(b, A_X9, false);
    a_str(b, A_XZR, A_X13, 0, 1); a_add_imm(b, A_X13, A_X13, 1); a_add_imm(b, A_X9, A_X9, -1);
    a_patch_b(b, a_b_ph(b), z1, false); a_patch_cbz(b, z1d, b->len, A_X9, false); b_u32(b, 0xD65F03C0U);

    c->rt_arena_create = b->len;
    a_stp_pre(b, A_FP, A_LR); a_stp_pre(b, A_X19, A_X20); a_mov_rr(b, A_X19, A_X0);
    a_add_imm(b, A_X1, A_X1, 4095); a_mov_imm(b, A_X9, (u64)-4096);
    b_u32(b, 0x8A000000U | ((u32)A_X9 << 16) | ((u32)A_X1 << 5) | (u32)A_X20);
    size_t nz = a_cbz_ph(b, A_X20, true); a_mov_imm(b, A_X20, 4096); a_patch_cbz(b, nz, b->len, A_X20, true);
    a_mov_imm(b, A_X0, 0); a_mov_rr(b, A_X1, A_X20); a_mov_imm(b, A_X2, 3);
    a_mov_imm(b, A_X3, 0x22); a_mov_imm(b, A_X4, (u64)-1); a_mov_imm(b, A_X5, 0); a_svc(b, 222);
    a_mov_imm(b, A_X9, (u64)-4096); b_u32(b, 0xEB00001FU | ((u32)A_X9 << 16) | ((u32)A_X0 << 5));
    size_t mok = a_bcc_ph(b, ACC_CC); a_patch_b(b, a_b_ph(b), c->rt_panic, false); a_patch_bcc(b, mok, b->len, ACC_CC);
    a_str(b, A_X0, A_X19, 0, 8); a_str(b, A_XZR, A_X19, 8, 8); a_str(b, A_X20, A_X19, 16, 8);
    a_ldp_post(b, A_X19, A_X20); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);

    c->rt_arena_destroy = b->len;
    a_stp_pre(b, A_FP, A_LR); a_stp_pre(b, A_X19, A_X20); a_mov_rr(b, A_X19, A_X0);
    a_ldr(b, A_X0, A_X19, 0, 8); size_t adn = a_cbz_ph(b, A_X0, false);
    a_ldr(b, A_X1, A_X19, 16, 8); a_svc(b, 215);
    a_str(b, A_XZR, A_X19, 0, 8); a_str(b, A_XZR, A_X19, 8, 8); a_str(b, A_XZR, A_X19, 16, 8);
    a_patch_cbz(b, adn, b->len, A_X0, false); a_ldp_post(b, A_X19, A_X20); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);

    c->rt_time_now_ns = b->len;
    a_add_imm(b, A_SP, A_SP, -16); a_mov_imm(b, A_X0, 1); a_mov_rr(b, A_X1, A_SP); a_svc(b, 113);
    a_ldr(b, A_X0, A_SP, 0, 8); a_mov_imm(b, A_X9, 1000000000ULL);
    b_u32(b, 0x9B007C00U | ((u32)A_X9 << 16) | ((u32)A_X0 << 5) | (u32)A_X0);
    a_ldr(b, A_X1, A_SP, 8, 8); a_add_rr(b, A_X0, A_X0, A_X1); a_add_imm(b, A_SP, A_SP, 16); b_u32(b, 0xD65F03C0U);

    c->rt_fs_write = b->len; a_mov_imm(b, A_X2, 0x1A4); size_t fwb = a_b_ph(b);
    c->rt_fs_write_exec = b->len; a_mov_imm(b, A_X2, 0x1ED); a_patch_b(b, fwb, b->len, false);
    a_stp_pre(b, A_FP, A_LR); a_stp_pre(b, A_X19, A_X20); a_stp_pre(b, A_X21, A_X22); a_add_imm(b, A_SP, A_SP, -1040);
    a_mov_rr(b, A_X19, A_X1); a_mov_rr(b, A_X20, A_X2);
    a_ldr(b, A_X9, A_X0, 0, 8); a_ldr(b, A_X10, A_X0, 8, 8); a_mov_rr(b, A_X13, A_SP);
    size_t cp1 = b->len; size_t cd1 = a_cbz_ph(b, A_X10, false);
    a_ldr(b, A_X14, A_X9, 0, 1); a_str(b, A_X14, A_X13, 0, 1);
    a_add_imm(b, A_X9, A_X9, 1); a_add_imm(b, A_X13, A_X13, 1); a_add_imm(b, A_X10, A_X10, -1);
    a_patch_b(b, a_b_ph(b), cp1, false); a_patch_cbz(b, cd1, b->len, A_X10, false); a_str(b, A_XZR, A_X13, 0, 1);
    a_mov_imm(b, A_X0, (u64)-100); a_mov_rr(b, A_X1, A_SP); a_mov_imm(b, A_X2, 0x241); a_mov_rr(b, A_X3, A_X20); a_svc(b, 56);
    b_u32(b, 0xEB00001FU | ((u32)A_XZR << 16) | ((u32)A_X0 << 5)); size_t fwf = a_bcc_ph(b, ACC_LT);
    a_mov_rr(b, A_X21, A_X0); a_ldr(b, A_X20, A_X19, 0, 8); a_ldr(b, A_X22, A_X19, 8, 8);
    size_t wlp = b->len; size_t wdn = a_cbz_ph(b, A_X22, false);
    a_mov_rr(b, A_X0, A_X21); a_mov_rr(b, A_X1, A_X20); a_mov_rr(b, A_X2, A_X22); a_svc(b, 64);
    b_u32(b, 0xEB00001FU | ((u32)A_XZR << 16) | ((u32)A_X0 << 5)); size_t werr = a_bcc_ph(b, ACC_LE);
    a_add_rr(b, A_X20, A_X20, A_X0); a_sub_rr(b, A_X22, A_X22, A_X0); a_patch_b(b, a_b_ph(b), wlp, false);
    a_patch_cbz(b, wdn, b->len, A_X22, false); a_patch_bcc(b, werr, b->len, ACC_LE);
    a_mov_rr(b, A_X0, A_X21); a_svc(b, 57); a_mov_imm(b, A_X0, 1); size_t fwe = a_b_ph(b);
    a_patch_bcc(b, fwf, b->len, ACC_LT); a_mov_imm(b, A_X0, 0); a_patch_b(b, fwe, b->len, false);
    a_add_imm(b, A_SP, A_SP, 1040); a_ldp_post(b, A_X21, A_X22); a_ldp_post(b, A_X19, A_X20); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);

    c->rt_fs_read = b->len;
    a_stp_pre(b, A_FP, A_LR); a_stp_pre(b, A_X19, A_X20); a_stp_pre(b, A_X21, A_X22); a_add_imm(b, A_SP, A_SP, -1040);
    a_mov_rr(b, A_X19, A_X0); a_mov_rr(b, A_X20, A_X1);
    a_ldr(b, A_X9, A_X2, 0, 8); a_ldr(b, A_X10, A_X2, 8, 8); a_mov_rr(b, A_X13, A_SP);
    size_t cp2 = b->len; size_t cd2 = a_cbz_ph(b, A_X10, false);
    a_ldr(b, A_X14, A_X9, 0, 1); a_str(b, A_X14, A_X13, 0, 1);
    a_add_imm(b, A_X9, A_X9, 1); a_add_imm(b, A_X13, A_X13, 1); a_add_imm(b, A_X10, A_X10, -1);
    a_patch_b(b, a_b_ph(b), cp2, false); a_patch_cbz(b, cd2, b->len, A_X10, false); a_str(b, A_XZR, A_X13, 0, 1);
    a_mov_imm(b, A_X0, (u64)-100); a_mov_rr(b, A_X1, A_SP); a_mov_imm(b, A_X2, 0); a_mov_imm(b, A_X3, 0); a_svc(b, 56);
    b_u32(b, 0xEB00001FU | ((u32)A_XZR << 16) | ((u32)A_X0 << 5)); size_t frf = a_bcc_ph(b, ACC_LT);
    a_mov_rr(b, A_X21, A_X0); a_mov_imm(b, A_X1, 0); a_mov_imm(b, A_X2, 2); a_svc(b, 62); a_mov_rr(b, A_X22, A_X0);
    a_mov_rr(b, A_X0, A_X21); a_mov_imm(b, A_X1, 0); a_mov_imm(b, A_X2, 0); a_svc(b, 62);
    a_mov_rr(b, A_X0, A_X19); a_mov_rr(b, A_X1, A_X20); a_mov_rr(b, A_X2, A_X22); a_mov_imm(b, A_X3, 1);
    em_call_at(c, c->rt_arena_alloc);
    a_mov_rr(b, A_X0, A_X21); a_ldr(b, A_X1, A_X19, 0, 8); a_mov_rr(b, A_X2, A_X22); a_svc(b, 63);
    a_str(b, A_X0, A_X19, 8, 8); a_mov_rr(b, A_X0, A_X21); a_svc(b, 57); size_t fre = a_b_ph(b);
    a_patch_bcc(b, frf, b->len, ACC_LT); a_str(b, A_XZR, A_X19, 0, 8); a_str(b, A_XZR, A_X19, 8, 8); a_patch_b(b, fre, b->len, false);
    a_add_imm(b, A_SP, A_SP, 1040); a_ldp_post(b, A_X21, A_X22); a_ldp_post(b, A_X19, A_X20); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);

    c->rt_os_argc = b->len;
    em_lea_bss(c, A_X9, 0); a_ldr(b, A_X0, A_X9, 0, 8); b_u32(b, 0xD65F03C0U);

    c->rt_os_arg = b->len;
    a_stp_pre(b, A_FP, A_LR); a_stp_pre(b, A_X19, A_X20); a_stp_pre(b, A_X21, A_X22);
    a_mov_rr(b, A_X19, A_X0); a_mov_rr(b, A_X20, A_X1);
    em_lea_bss(c, A_X9, 0); a_ldr(b, A_X10, A_X9, 0, 8);
    b_u32(b, 0xEB00001FU | ((u32)A_X10 << 16) | ((u32)A_X2 << 5)); size_t aoob = a_bcc_ph(b, ACC_CS);
    a_ldr(b, A_X10, A_X9, 8, 8); a_mov_imm(b, A_X13, 3);
    b_u32(b, 0x9AC02000U | ((u32)A_X13 << 16) | ((u32)A_X2 << 5) | (u32)A_X13);
    a_add_rr(b, A_X10, A_X10, A_X13); a_ldr(b, A_X21, A_X10, 0, 8); a_mov_imm(b, A_X22, 0);
    size_t sll = b->len; a_add_rr(b, A_X9, A_X21, A_X22); a_ldr(b, A_X10, A_X9, 0, 1);
    size_t sld = a_cbz_ph(b, A_X10, false); a_add_imm(b, A_X22, A_X22, 1); a_patch_b(b, a_b_ph(b), sll, false);
    a_patch_cbz(b, sld, b->len, A_X10, false);
    a_mov_rr(b, A_X0, A_X19); a_mov_rr(b, A_X1, A_X20); a_mov_rr(b, A_X2, A_X22); a_mov_imm(b, A_X3, 1);
    em_call_at(c, c->rt_arena_alloc);
    a_ldr(b, A_X9, A_X19, 0, 8); a_mov_rr(b, A_X10, A_X21); a_mov_rr(b, A_X13, A_X22);
    size_t acp = b->len; size_t acd = a_cbz_ph(b, A_X13, false);
    a_ldr(b, A_X14, A_X10, 0, 1); a_str(b, A_X14, A_X9, 0, 1);
    a_add_imm(b, A_X9, A_X9, 1); a_add_imm(b, A_X10, A_X10, 1); a_add_imm(b, A_X13, A_X13, -1);
    a_patch_b(b, a_b_ph(b), acp, false); a_patch_cbz(b, acd, b->len, A_X13, false); size_t aend = a_b_ph(b);
    a_patch_bcc(b, aoob, b->len, ACC_CS); a_str(b, A_XZR, A_X19, 0, 8); a_str(b, A_XZR, A_X19, 8, 8);
    a_patch_b(b, aend, b->len, false);
    a_ldp_post(b, A_X21, A_X22); a_ldp_post(b, A_X19, A_X20); a_ldp_post(b, A_FP, A_LR); b_u32(b, 0xD65F03C0U);

    c->rt_os_run = b->len; a_mov_imm(b, A_X0, 0); b_u32(b, 0xD65F03C0U);

    c->rt_start = b->len;
    a_ldr(b, A_X10, A_SP, 0, 8); a_add_imm(b, A_X13, A_SP, 8);
    em_lea_bss(c, A_X9, 0); a_str(b, A_X10, A_X9, 0, 8); a_str(b, A_X13, A_X9, 8, 8);
}
