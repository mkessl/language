#include "common.h"

u32 r_r(u32 f7, int rs2, int rs1, u32 f3, int rd, u32 op) {
    return ((f7 & 127U) << 25) | ((u32)rs2 << 20) | ((u32)rs1 << 15) | ((f3 & 7U) << 12) | ((u32)rd << 7) | (op & 127U);
}

u32 r_i(i64 imm, int rs1, u32 f3, int rd, u32 op) {
    return (((u32)imm & 4095U) << 20) | ((u32)rs1 << 15) | ((f3 & 7U) << 12) | ((u32)rd << 7) | (op & 127U);
}

u32 r_s(i64 imm, int rs2, int rs1, u32 f3, u32 op) {
    u32 u = (u32)imm;
    return (((u >> 5) & 127U) << 25) | ((u32)rs2 << 20) | ((u32)rs1 << 15) | ((f3 & 7U) << 12) | ((u & 31U) << 7) | (op & 127U);
}

u32 r_u(i64 imm, int rd, u32 op) { return ((u32)imm & 0xFFFFF000U) | ((u32)rd << 7) | (op & 127U); }

u32 r_b(u32 f3, int rs1, int rs2, i64 off) {
    u32 u = (u32)off;
    return (((u >> 12) & 1U) << 31) | (((u >> 5) & 63U) << 25) | ((u32)rs2 << 20) | ((u32)rs1 << 15) |
           ((f3 & 7U) << 12) | (((u >> 1) & 15U) << 8) | (((u >> 11) & 1U) << 7) | 0x63U;
}

u32 r_j(int rd, i64 off) {
    u32 u = (u32)off;
    return (((u >> 20) & 1U) << 31) | (((u >> 1) & 1023U) << 21) | (((u >> 11) & 1U) << 20) |
           (((u >> 12) & 255U) << 12) | ((u32)rd << 7) | 0x6FU;
}

void r_addi(Buf *b, int d, int s, i64 imm) { b_u32(b, r_i(imm, s, 0, d, 0x13)); }
void r_mv(Buf *b, int d, int s) { if (d != s) r_addi(b, d, s, 0); }

void r_li(Buf *b, int d, i64 v) {
    if (v >= -2048 && v <= 2047) { r_addi(b, d, R_ZERO, v); return; }
    if (v >= -2147483648LL && v <= 2147481599LL) {
        i64 lo = v & 4095; if (lo >= 2048) lo -= 4096;
        b_u32(b, r_u(v - lo, d, 0x37));
        if (lo) r_addi(b, d, d, lo);
        return;
    }
    r_li(b, d, v >> 32);
    b_u32(b, r_i(10, d, 1, d, 0x13)); if ((v >> 22) & 1023) r_addi(b, d, d, (v >> 22) & 1023);
    b_u32(b, r_i(11, d, 1, d, 0x13)); if ((v >> 11) & 2047) r_addi(b, d, d, (v >> 11) & 2047);
    b_u32(b, r_i(11, d, 1, d, 0x13)); if (v & 2047)         r_addi(b, d, d, v & 2047);
}

void r_add_imm(Buf *b, int d, int s, i64 imm) {
    if (imm == 0) { r_mv(b, d, s); return; }
    if (imm >= -2048 && imm <= 2047) r_addi(b, d, s, imm);
    else { r_li(b, R_T2, imm); b_u32(b, r_r(0, R_T2, s, 0, d, 0x33)); }
}

void r_load(Buf *b, int rd, int base, i64 off, int sz) {
    int br = base; i64 d = off;
    if (d < -2048 || d > 2047) { r_add_imm(b, R_T2, base, d); br = R_T2; d = 0; }
    b_u32(b, r_i(d, br, sz == 1 ? 4U : 3U, rd, 0x03));
}

void r_store(Buf *b, int base, i64 off, int rs2, int sz) {
    int br = base; i64 d = off;
    if (d < -2048 || d > 2047) { r_add_imm(b, R_T2, base, d); br = R_T2; d = 0; }
    b_u32(b, r_s(d, rs2, br, sz == 1 ? 0U : 3U, 0x23));
}

void r_ecall(Buf *b, i64 nr) { r_li(b, R_A7, nr); b_u32(b, 0x00000073U); }

size_t r_call_ph(Buf *b) {
    size_t p = b->len;
    b_u32(b, r_u(0, R_T3, 0x17));
    b_u32(b, r_i(0, R_T3, 0, R_RA, 0x67));
    return p;
}

void r_patch_call(Buf *b, size_t p, int rd, size_t tgt) {
    i64 delta = (i64)tgt - (i64)p;
    i64 lo = delta & 4095; if (lo >= 2048) lo -= 4096;
    p_u32(b, p, r_u(delta - lo, R_T3, 0x17));
    p_u32(b, p + 4, r_i(lo, R_T3, 0, rd, 0x67));
}

size_t r_jal_ph(Buf *b) { size_t p = b->len; b_u32(b, r_j(R_ZERO, 0)); return p; }
void r_patch_jal(Buf *b, size_t p, size_t tgt) { p_u32(b, p, r_j(R_ZERO, (i64)tgt - (i64)p)); }

void emit_runtime_rv64(Compiler *c, size_t ro_minus, size_t ro_true, size_t ro_false, size_t ro_panic) {
    Buf *b = &c->code;

    c->rt_exit = b->len;
    r_ecall(b, 93); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_write = b->len;
    r_mv(b, R_A2, R_A1); r_mv(b, R_A1, R_A0); r_li(b, R_A0, 1); r_ecall(b, 64); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_panic = b->len;
    em_lea_ro(c, R_A1, ro_panic); r_li(b, R_A2, 20); r_li(b, R_A0, 2); r_ecall(b, 64);
    r_li(b, R_A0, 1); r_patch_call(b, r_call_ph(b), R_ZERO, c->rt_exit);

    c->rt_print_u64 = b->len;
    r_addi(b, R_SP, R_SP, -48); r_store(b, R_SP, 40, R_RA, 8);
    r_addi(b, R_A1, R_SP, 32); r_li(b, R_A2, 10);
    size_t lp = b->len;
    b_u32(b, r_r(0x01, R_A2, R_A0, 7, R_A3, 0x33)); r_addi(b, R_A3, R_A3, 48);
    r_addi(b, R_A1, R_A1, -1); r_store(b, R_A1, 0, R_A3, 1);
    b_u32(b, r_r(0x01, R_A2, R_A0, 5, R_A0, 0x33));
    b_u32(b, r_b(1, R_A0, R_ZERO, (i64)lp - (i64)b->len));
    r_mv(b, R_A0, R_A1); r_addi(b, R_A2, R_SP, 32); b_u32(b, r_r(0x20, R_A0, R_A2, 0, R_A1, 0x33));
    em_call_at(c, c->rt_write);
    r_load(b, R_RA, R_SP, 40, 8); r_addi(b, R_SP, R_SP, 48); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_print_i64 = b->len;
    r_addi(b, R_SP, R_SP, -32); r_store(b, R_SP, 24, R_RA, 8); r_store(b, R_SP, 16, R_S1, 8); r_mv(b, R_S1, R_A0);
    size_t pge = b->len; b_u32(b, 0);
    em_lea_ro(c, R_A0, ro_minus); r_li(b, R_A1, 1); em_call_at(c, c->rt_write);
    b_u32(b, r_r(0x20, R_S1, R_ZERO, 0, R_S1, 0x33));
    p_u32(b, pge, r_b(5, R_S1, R_ZERO, (i64)b->len - (i64)pge));
    r_mv(b, R_A0, R_S1); em_call_at(c, c->rt_print_u64);
    r_load(b, R_S1, R_SP, 16, 8); r_load(b, R_RA, R_SP, 24, 8); r_addi(b, R_SP, R_SP, 32); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_print_bool = b->len;
    size_t bf = b->len; b_u32(b, 0);
    em_lea_ro(c, R_A0, ro_true); r_li(b, R_A1, 4); r_patch_call(b, r_call_ph(b), R_ZERO, c->rt_write);
    p_u32(b, bf, r_b(0, R_A0, R_ZERO, (i64)b->len - (i64)bf));
    em_lea_ro(c, R_A0, ro_false); r_li(b, R_A1, 5); r_patch_call(b, r_call_ph(b), R_ZERO, c->rt_write);

    c->rt_str_eq = b->len;
    r_load(b, R_T0, R_A0, 8, 8); r_load(b, R_T1, R_A1, 8, 8);
    size_t sne = b->len; b_u32(b, 0);
    r_load(b, R_T1, R_A0, 0, 8); r_load(b, R_T4, R_A1, 0, 8);
    size_t slp = b->len; size_t syes = b->len; b_u32(b, 0);
    r_load(b, R_T5, R_T1, 0, 1); r_load(b, R_T6, R_T4, 0, 1);
    size_t sno = b->len; b_u32(b, 0);
    r_addi(b, R_T1, R_T1, 1); r_addi(b, R_T4, R_T4, 1); r_addi(b, R_T0, R_T0, -1); r_patch_jal(b, r_jal_ph(b), slp);
    p_u32(b, syes, r_b(0, R_T0, R_ZERO, (i64)b->len - (i64)syes)); r_li(b, R_A0, 1); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));
    p_u32(b, sne, r_b(1, R_T0, R_T1, (i64)b->len - (i64)sne));
    p_u32(b, sno, r_b(1, R_T5, R_T6, (i64)b->len - (i64)sno)); r_li(b, R_A0, 0); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_arena_alloc = b->len;
    b_u32(b, r_r(0x01, R_A3, R_A2, 0, R_T0, 0x33));
    r_load(b, R_T1, R_A1, 8, 8); r_addi(b, R_T1, R_T1, 7); b_u32(b, r_i(-8, R_T1, 7, R_T1, 0x13));
    b_u32(b, r_r(0, R_T0, R_T1, 0, R_T4, 0x33)); r_load(b, R_T5, R_A1, 16, 8);
    size_t aok = b->len; b_u32(b, 0); r_patch_call(b, r_call_ph(b), R_ZERO, c->rt_panic);
    p_u32(b, aok, r_b(7, R_T5, R_T4, (i64)b->len - (i64)aok));
    r_store(b, R_A1, 8, R_T4, 8); r_load(b, R_T4, R_A1, 0, 8); b_u32(b, r_r(0, R_T1, R_T4, 0, R_T4, 0x33));
    r_store(b, R_A0, 0, R_T4, 8); r_store(b, R_A0, 8, R_A2, 8);
    r_li(b, R_T5, 8); size_t z8 = b->len; size_t z8d = b->len; b_u32(b, 0);
    r_store(b, R_T4, 0, R_ZERO, 8); r_addi(b, R_T4, R_T4, 8); r_addi(b, R_T0, R_T0, -8); r_patch_jal(b, r_jal_ph(b), z8);
    p_u32(b, z8d, r_b(6, R_T0, R_T5, (i64)b->len - (i64)z8d));
    size_t z1 = b->len; size_t z1d = b->len; b_u32(b, 0);
    r_store(b, R_T4, 0, R_ZERO, 1); r_addi(b, R_T4, R_T4, 1); r_addi(b, R_T0, R_T0, -1); r_patch_jal(b, r_jal_ph(b), z1);
    p_u32(b, z1d, r_b(0, R_T0, R_ZERO, (i64)b->len - (i64)z1d)); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_arena_create = b->len;
    r_addi(b, R_SP, R_SP, -32); r_store(b, R_SP, 24, R_RA, 8); r_store(b, R_SP, 16, R_S1, 8); r_store(b, R_SP, 8, R_S2, 8);
    r_mv(b, R_S1, R_A0); r_add_imm(b, R_A1, R_A1, 4095); r_li(b, R_T0, -4096);
    b_u32(b, r_r(0, R_T0, R_A1, 7, R_S2, 0x33));
    size_t nz = b->len; b_u32(b, 0); r_li(b, R_S2, 4096); p_u32(b, nz, r_b(1, R_S2, R_ZERO, (i64)b->len - (i64)nz));
    r_li(b, R_A0, 0); r_mv(b, R_A1, R_S2); r_li(b, R_A2, 3); r_li(b, R_A3, 0x22); r_li(b, R_A4, -1); r_li(b, R_A5, 0); r_ecall(b, 222);
    r_li(b, R_T0, -4096); size_t mok = b->len; b_u32(b, 0); r_patch_call(b, r_call_ph(b), R_ZERO, c->rt_panic);
    p_u32(b, mok, r_b(6, R_A0, R_T0, (i64)b->len - (i64)mok));
    r_store(b, R_S1, 0, R_A0, 8); r_store(b, R_S1, 8, R_ZERO, 8); r_store(b, R_S1, 16, R_S2, 8);
    r_load(b, R_S2, R_SP, 8, 8); r_load(b, R_S1, R_SP, 16, 8); r_load(b, R_RA, R_SP, 24, 8); r_addi(b, R_SP, R_SP, 32); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_arena_destroy = b->len;
    r_addi(b, R_SP, R_SP, -16); r_store(b, R_SP, 8, R_S1, 8); r_mv(b, R_S1, R_A0);
    r_load(b, R_A0, R_S1, 0, 8); size_t adn = b->len; b_u32(b, 0);
    r_load(b, R_A1, R_S1, 16, 8); r_ecall(b, 215);
    r_store(b, R_S1, 0, R_ZERO, 8); r_store(b, R_S1, 8, R_ZERO, 8); r_store(b, R_S1, 16, R_ZERO, 8);
    p_u32(b, adn, r_b(0, R_A0, R_ZERO, (i64)b->len - (i64)adn));
    r_load(b, R_S1, R_SP, 8, 8); r_addi(b, R_SP, R_SP, 16); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_time_now_ns = b->len;
    r_addi(b, R_SP, R_SP, -16); r_li(b, R_A0, 1); r_mv(b, R_A1, R_SP); r_ecall(b, 113);
    r_load(b, R_A0, R_SP, 0, 8); r_li(b, R_T0, 1000000000LL); b_u32(b, r_r(0x01, R_T0, R_A0, 0, R_A0, 0x33));
    r_load(b, R_T1, R_SP, 8, 8); b_u32(b, r_r(0, R_T1, R_A0, 0, R_A0, 0x33)); r_addi(b, R_SP, R_SP, 16); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_fs_write = b->len; r_li(b, R_A2, 0x1A4); size_t fwb = r_jal_ph(b);
    c->rt_fs_write_exec = b->len; r_li(b, R_A2, 0x1ED); r_patch_jal(b, fwb, b->len);
    r_add_imm(b, R_SP, R_SP, -1072); r_store(b, R_SP, 1064, R_RA, 8); r_store(b, R_SP, 1056, R_S1, 8);
    r_store(b, R_SP, 1048, R_S2, 8); r_store(b, R_SP, 1040, R_S3, 8); r_store(b, R_SP, 1032, R_S4, 8);
    r_mv(b, R_S1, R_A1); r_mv(b, R_S2, R_A2);
    r_load(b, R_T0, R_A0, 0, 8); r_load(b, R_T1, R_A0, 8, 8); r_mv(b, R_T4, R_SP);
    size_t cp1 = b->len; size_t cd1 = b->len; b_u32(b, 0);
    r_load(b, R_T5, R_T0, 0, 1); r_store(b, R_T4, 0, R_T5, 1);
    r_addi(b, R_T0, R_T0, 1); r_addi(b, R_T4, R_T4, 1); r_addi(b, R_T1, R_T1, -1); r_patch_jal(b, r_jal_ph(b), cp1);
    p_u32(b, cd1, r_b(0, R_T1, R_ZERO, (i64)b->len - (i64)cd1)); r_store(b, R_T4, 0, R_ZERO, 1);
    r_li(b, R_A0, -100); r_mv(b, R_A1, R_SP); r_li(b, R_A2, 0x241); r_mv(b, R_A3, R_S2); r_ecall(b, 56);
    size_t fwf = b->len; b_u32(b, 0); r_mv(b, R_S3, R_A0);
    r_load(b, R_S2, R_S1, 0, 8); r_load(b, R_S4, R_S1, 8, 8);
    size_t wlp = b->len; size_t wdn = b->len; b_u32(b, 0);
    r_mv(b, R_A0, R_S3); r_mv(b, R_A1, R_S2); r_mv(b, R_A2, R_S4); r_ecall(b, 64);
    size_t werr = b->len; b_u32(b, 0);
    b_u32(b, r_r(0, R_A0, R_S2, 0, R_S2, 0x33)); b_u32(b, r_r(0x20, R_A0, R_S4, 0, R_S4, 0x33)); r_patch_jal(b, r_jal_ph(b), wlp);
    p_u32(b, wdn, r_b(0, R_S4, R_ZERO, (i64)b->len - (i64)wdn)); p_u32(b, werr, r_b(5, R_ZERO, R_A0, (i64)b->len - (i64)werr));
    r_mv(b, R_A0, R_S3); r_ecall(b, 57); r_li(b, R_A0, 1); size_t fwe = r_jal_ph(b);
    p_u32(b, fwf, r_b(4, R_A0, R_ZERO, (i64)b->len - (i64)fwf)); r_li(b, R_A0, 0); r_patch_jal(b, fwe, b->len);
    r_load(b, R_S4, R_SP, 1032, 8); r_load(b, R_S3, R_SP, 1040, 8); r_load(b, R_S2, R_SP, 1048, 8);
    r_load(b, R_S1, R_SP, 1056, 8); r_load(b, R_RA, R_SP, 1064, 8); r_add_imm(b, R_SP, R_SP, 1072); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_fs_read = b->len;
    r_add_imm(b, R_SP, R_SP, -1072); r_store(b, R_SP, 1064, R_RA, 8); r_store(b, R_SP, 1056, R_S1, 8);
    r_store(b, R_SP, 1048, R_S2, 8); r_store(b, R_SP, 1040, R_S3, 8); r_store(b, R_SP, 1032, R_S4, 8);
    r_mv(b, R_S1, R_A0); r_mv(b, R_S2, R_A1);
    r_load(b, R_T0, R_A2, 0, 8); r_load(b, R_T1, R_A2, 8, 8); r_mv(b, R_T4, R_SP);
    size_t cp2 = b->len; size_t cd2 = b->len; b_u32(b, 0);
    r_load(b, R_T5, R_T0, 0, 1); r_store(b, R_T4, 0, R_T5, 1);
    r_addi(b, R_T0, R_T0, 1); r_addi(b, R_T4, R_T4, 1); r_addi(b, R_T1, R_T1, -1); r_patch_jal(b, r_jal_ph(b), cp2);
    p_u32(b, cd2, r_b(0, R_T1, R_ZERO, (i64)b->len - (i64)cd2)); r_store(b, R_T4, 0, R_ZERO, 1);
    r_li(b, R_A0, -100); r_mv(b, R_A1, R_SP); r_li(b, R_A2, 0); r_li(b, R_A3, 0); r_ecall(b, 56);
    size_t frf = b->len; b_u32(b, 0); r_mv(b, R_S3, R_A0);
    r_li(b, R_A1, 0); r_li(b, R_A2, 2); r_ecall(b, 62); r_mv(b, R_S4, R_A0);
    r_mv(b, R_A0, R_S3); r_li(b, R_A1, 0); r_li(b, R_A2, 0); r_ecall(b, 62);
    r_mv(b, R_A0, R_S1); r_mv(b, R_A1, R_S2); r_mv(b, R_A2, R_S4); r_li(b, R_A3, 1); em_call_at(c, c->rt_arena_alloc);
    r_mv(b, R_A0, R_S3); r_load(b, R_A1, R_S1, 0, 8); r_mv(b, R_A2, R_S4); r_ecall(b, 63);
    r_store(b, R_S1, 8, R_A0, 8); r_mv(b, R_A0, R_S3); r_ecall(b, 57); size_t fre = r_jal_ph(b);
    p_u32(b, frf, r_b(4, R_A0, R_ZERO, (i64)b->len - (i64)frf));
    r_store(b, R_S1, 0, R_ZERO, 8); r_store(b, R_S1, 8, R_ZERO, 8); r_patch_jal(b, fre, b->len);
    r_load(b, R_S4, R_SP, 1032, 8); r_load(b, R_S3, R_SP, 1040, 8); r_load(b, R_S2, R_SP, 1048, 8);
    r_load(b, R_S1, R_SP, 1056, 8); r_load(b, R_RA, R_SP, 1064, 8); r_add_imm(b, R_SP, R_SP, 1072); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_os_argc = b->len;
    em_lea_bss(c, R_T0, 0); r_load(b, R_A0, R_T0, 0, 8); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_os_arg = b->len;
    r_addi(b, R_SP, R_SP, -48); r_store(b, R_SP, 40, R_RA, 8); r_store(b, R_SP, 32, R_S1, 8);
    r_store(b, R_SP, 24, R_S2, 8); r_store(b, R_SP, 16, R_S3, 8); r_store(b, R_SP, 8, R_S4, 8);
    r_mv(b, R_S1, R_A0); r_mv(b, R_S2, R_A1);
    em_lea_bss(c, R_T0, 0); r_load(b, R_T1, R_T0, 0, 8); size_t aoob = b->len; b_u32(b, 0);
    r_load(b, R_T4, R_T0, 8, 8); b_u32(b, r_i(3, R_A2, 1, R_T5, 0x13)); b_u32(b, r_r(0, R_T5, R_T4, 0, R_T4, 0x33));
    r_load(b, R_S3, R_T4, 0, 8); r_li(b, R_S4, 0);
    size_t sll = b->len; b_u32(b, r_r(0, R_S4, R_S3, 0, R_T0, 0x33)); r_load(b, R_T1, R_T0, 0, 1);
    size_t sld = b->len; b_u32(b, 0); r_addi(b, R_S4, R_S4, 1); r_patch_jal(b, r_jal_ph(b), sll);
    p_u32(b, sld, r_b(0, R_T1, R_ZERO, (i64)b->len - (i64)sld));
    r_mv(b, R_A0, R_S1); r_mv(b, R_A1, R_S2); r_mv(b, R_A2, R_S4); r_li(b, R_A3, 1); em_call_at(c, c->rt_arena_alloc);
    r_load(b, R_T0, R_S1, 0, 8); r_mv(b, R_T1, R_S3); r_mv(b, R_T4, R_S4);
    size_t acp = b->len; size_t acd = b->len; b_u32(b, 0);
    r_load(b, R_T5, R_T1, 0, 1); r_store(b, R_T0, 0, R_T5, 1);
    r_addi(b, R_T0, R_T0, 1); r_addi(b, R_T1, R_T1, 1); r_addi(b, R_T4, R_T4, -1); r_patch_jal(b, r_jal_ph(b), acp);
    p_u32(b, acd, r_b(0, R_T4, R_ZERO, (i64)b->len - (i64)acd)); size_t aend = r_jal_ph(b);
    p_u32(b, aoob, r_b(7, R_A2, R_T1, (i64)b->len - (i64)aoob));
    r_store(b, R_S1, 0, R_ZERO, 8); r_store(b, R_S1, 8, R_ZERO, 8); r_patch_jal(b, aend, b->len);
    r_load(b, R_S4, R_SP, 8, 8); r_load(b, R_S3, R_SP, 16, 8); r_load(b, R_S2, R_SP, 24, 8);
    r_load(b, R_S1, R_SP, 32, 8); r_load(b, R_RA, R_SP, 40, 8); r_addi(b, R_SP, R_SP, 48); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_os_run = b->len; r_li(b, R_A0, 0); b_u32(b, r_i(0, R_RA, 0, R_ZERO, 0x67));

    c->rt_start = b->len;
    r_load(b, R_T1, R_SP, 0, 8); r_addi(b, R_T4, R_SP, 8);
    em_lea_bss(c, R_T0, 0); r_store(b, R_T0, 0, R_T1, 8); r_store(b, R_T0, 8, R_T4, 8);
}
