#include "common.h"

void x_rex(Buf *b, int w, int r, int x, int rb) {
    b_u8(b, (u8)(0x40 | (w ? 8 : 0) | ((r >> 3) << 2) | ((x >> 3) << 1) | (rb >> 3)));
}

void x_mov_rr(Buf *b, int dst, int src) {
    if (dst == src) return;
    x_rex(b, 1, src, 0, dst); b_u8(b, 0x89); b_u8(b, (u8)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}

void x_mov_ri(Buf *b, int dst, u64 v) {
    if (v == 0) {
        if (dst >= 8) x_rex(b, 0, dst, 0, dst);
        b_u8(b, 0x31); b_u8(b, (u8)(0xC0 | ((dst & 7) << 3) | (dst & 7)));
    } else if (v <= 0x7FFFFFFFULL) {
        if (dst >= 8) x_rex(b, 0, 0, 0, dst);
        b_u8(b, (u8)(0xB8 + (dst & 7))); b_u32(b, (u32)v);
    } else {
        x_rex(b, 1, 0, 0, dst); b_u8(b, (u8)(0xB8 + (dst & 7))); b_u64(b, v);
    }
}

static void x_mem(Buf *b, int reg, int base, i64 off) {
    int r = reg & 7, m = base & 7;
    if (off == 0 && m != 5) {
        b_u8(b, (u8)((r << 3) | m));
        if (m == 4) b_u8(b, 0x24);
    } else if (off >= -128 && off <= 127) {
        b_u8(b, (u8)(0x40 | (r << 3) | m));
        if (m == 4) b_u8(b, 0x24);
        b_u8(b, (u8)(i64)off);
    } else {
        b_u8(b, (u8)(0x80 | (r << 3) | m));
        if (m == 4) b_u8(b, 0x24);
        b_u32(b, (u32)(int32_t)off);
    }
}

void x_load(Buf *b, int dst, int base, i64 off, int sz) {
    if (sz == 1) { x_rex(b, 0, dst, 0, base); b_u8(b, 0x0F); b_u8(b, 0xB6); x_mem(b, dst, base, off); }
    else         { x_rex(b, 1, dst, 0, base); b_u8(b, 0x8B); x_mem(b, dst, base, off); }
}

void x_store(Buf *b, int base, i64 off, int src, int sz) {
    if (sz == 1) { x_rex(b, 0, src, 0, base); b_u8(b, 0x88); x_mem(b, src, base, off); }
    else         { x_rex(b, 1, src, 0, base); b_u8(b, 0x89); x_mem(b, src, base, off); }
}

void x_lea(Buf *b, int dst, int base, i64 off) {
    x_rex(b, 1, dst, 0, base); b_u8(b, 0x8D); x_mem(b, dst, base, off);
}

void x_alu_rr(Buf *b, u8 op, int dst, int src) {
    x_rex(b, 1, src, 0, dst); b_u8(b, op); b_u8(b, (u8)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}

void x_alu_ri32(Buf *b, int ext, int dst, int32_t imm) {
    x_rex(b, 1, 0, 0, dst); b_u8(b, 0x81); b_u8(b, (u8)(0xC0 | (ext << 3) | (dst & 7))); b_u32(b, (u32)imm);
}

void x_push(Buf *b, int r) { if (r >= 8) b_u8(b, 0x41); b_u8(b, (u8)(0x50 + (r & 7))); }
void x_pop(Buf *b, int r)  { if (r >= 8) b_u8(b, 0x41); b_u8(b, (u8)(0x58 + (r & 7))); }
size_t x_jmp_ph(Buf *b)    { b_u8(b, 0xE9); size_t p = b->len; b_u32(b, 0); return p; }
size_t x_jcc_ph(Buf *b, u8 cc) { b_u8(b, 0x0F); b_u8(b, (u8)(0x80 + cc)); size_t p = b->len; b_u32(b, 0); return p; }
size_t x_call_ph(Buf *b)   { b_u8(b, 0xE8); size_t p = b->len; b_u32(b, 0); return p; }
void x_patch32(Buf *b, size_t p, size_t tgt) { p_u32(b, p, (u32)((int32_t)(tgt - (p + 4)))); }
void x_lea_rip(Buf *b, int dst) { x_rex(b, 1, dst, 0, 0); b_u8(b, 0x8D); b_u8(b, (u8)(((dst & 7) << 3) | 5)); b_u32(b, 0); }

void emit_runtime_x64(Compiler *c, size_t ro_minus, size_t ro_true, size_t ro_false, size_t ro_panic) {
    Buf *b = &c->code;

    c->rt_exit = b->len;
    x_mov_ri(b, X_RAX, 60); b_u8(b, 0x0F); b_u8(b, 0x05);

    c->rt_write = b->len;
    x_mov_rr(b, X_RDX, X_RSI); x_mov_rr(b, X_RSI, X_RDI);
    x_mov_ri(b, X_RDI, 1); x_mov_ri(b, X_RAX, 1); b_u8(b, 0x0F); b_u8(b, 0x05); b_u8(b, 0xC3);

    c->rt_panic = b->len;
    em_lea_ro(c, X_RSI, ro_panic); x_mov_ri(b, X_RDX, 20);
    x_mov_ri(b, X_RDI, 2); x_mov_ri(b, X_RAX, 1); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_mov_ri(b, X_RDI, 1); em_call_at(c, c->rt_exit);

    c->rt_print_u64 = b->len;
    x_push(b, X_RBP); x_mov_rr(b, X_RBP, X_RSP); x_alu_ri32(b, 5, X_RSP, 32);
    x_mov_rr(b, X_RAX, X_RDI); x_lea(b, X_RSI, X_RBP, 0); x_mov_ri(b, X_RCX, 10);
    size_t lp = b->len;
    x_mov_ri(b, X_RDX, 0); x_rex(b, 1, 0, 0, X_RCX); b_u8(b, 0xF7); b_u8(b, 0xF1);
    x_alu_ri32(b, 0, X_RDX, 48); x_alu_ri32(b, 5, X_RSI, 1); x_store(b, X_RSI, 0, X_RDX, 1);
    x_alu_rr(b, 0x85, X_RAX, X_RAX);
    size_t j = x_jcc_ph(b, 5); x_patch32(b, j, lp);
    x_mov_rr(b, X_RDI, X_RSI); x_mov_rr(b, X_RSI, X_RBP); x_alu_rr(b, 0x29, X_RSI, X_RDI);
    em_call_at(c, c->rt_write);
    x_mov_rr(b, X_RSP, X_RBP); x_pop(b, X_RBP); b_u8(b, 0xC3);

    c->rt_print_i64 = b->len;
    x_push(b, X_RBX); x_mov_rr(b, X_RBX, X_RDI);
    x_alu_rr(b, 0x85, X_RBX, X_RBX);
    size_t pge = x_jcc_ph(b, 13);
    em_lea_ro(c, X_RDI, ro_minus); x_mov_ri(b, X_RSI, 1); em_call_at(c, c->rt_write);
    x_rex(b, 1, 0, 0, X_RBX); b_u8(b, 0xF7); b_u8(b, 0xDB);
    x_patch32(b, pge, b->len);
    x_mov_rr(b, X_RDI, X_RBX); em_call_at(c, c->rt_print_u64);
    x_pop(b, X_RBX); b_u8(b, 0xC3);

    c->rt_print_bool = b->len;
    x_alu_rr(b, 0x85, X_RDI, X_RDI);
    size_t bf = x_jcc_ph(b, 4);
    em_lea_ro(c, X_RDI, ro_true); x_mov_ri(b, X_RSI, 4);
    size_t bd = x_jmp_ph(b); x_patch32(b, bf, b->len);
    em_lea_ro(c, X_RDI, ro_false); x_mov_ri(b, X_RSI, 5);
    x_patch32(b, bd, b->len);
    size_t tw = x_jmp_ph(b); x_patch32(b, tw, c->rt_write);

    c->rt_str_eq = b->len;
    x_load(b, X_RCX, X_RDI, 8, 8); x_load(b, X_RDX, X_RSI, 8, 8);
    x_alu_rr(b, 0x39, X_RCX, X_RDX);
    size_t sne = x_jcc_ph(b, 5);
    x_load(b, X_R8, X_RDI, 0, 8); x_load(b, X_R9, X_RSI, 0, 8);
    size_t slp = b->len;
    x_alu_rr(b, 0x85, X_RCX, X_RCX); size_t syes = x_jcc_ph(b, 4);
    x_load(b, X_RAX, X_R8, 0, 1); x_load(b, X_RDX, X_R9, 0, 1);
    x_alu_rr(b, 0x39, X_RAX, X_RDX); size_t sno = x_jcc_ph(b, 5);
    x_alu_ri32(b, 0, X_R8, 1); x_alu_ri32(b, 0, X_R9, 1); x_alu_ri32(b, 5, X_RCX, 1);
    size_t sbk = x_jmp_ph(b); x_patch32(b, sbk, slp);
    x_patch32(b, syes, b->len); x_mov_ri(b, X_RAX, 1); b_u8(b, 0xC3);
    x_patch32(b, sne, b->len); x_patch32(b, sno, b->len); x_mov_ri(b, X_RAX, 0); b_u8(b, 0xC3);

    c->rt_arena_alloc = b->len;
    x_mov_rr(b, X_R8, X_RDX);
    x_rex(b, 1, X_R8, 0, X_RCX); b_u8(b, 0x0F); b_u8(b, 0xAF); b_u8(b, 0xC1);
    x_load(b, X_R9, X_RSI, 8, 8); x_alu_ri32(b, 0, X_R9, 7); x_alu_ri32(b, 4, X_R9, -8);
    x_mov_rr(b, X_R10, X_R9); x_alu_rr(b, 0x01, X_R10, X_R8);
    x_load(b, X_R11, X_RSI, 16, 8); x_alu_rr(b, 0x39, X_R11, X_R10);
    size_t aok = x_jcc_ph(b, 3);
    em_call_at(c, c->rt_panic);
    x_patch32(b, aok, b->len);
    x_store(b, X_RSI, 8, X_R10, 8);
    x_load(b, X_RAX, X_RSI, 0, 8); x_alu_rr(b, 0x01, X_RAX, X_R9);
    x_store(b, X_RDI, 0, X_RAX, 8); x_store(b, X_RDI, 8, X_RDX, 8);
    x_push(b, X_RDI); x_mov_rr(b, X_RDI, X_RAX); x_mov_rr(b, X_RCX, X_R8); x_mov_ri(b, X_RAX, 0);
    b_u8(b, 0xF3); b_u8(b, 0xAA); x_pop(b, X_RDI); b_u8(b, 0xC3);

    c->rt_arena_create = b->len;
    x_push(b, X_RBX); x_push(b, X_R12); x_mov_rr(b, X_RBX, X_RDI);
    x_alu_ri32(b, 0, X_RSI, 4095); x_alu_ri32(b, 4, X_RSI, -4096);
    x_alu_rr(b, 0x85, X_RSI, X_RSI); size_t nz = x_jcc_ph(b, 5); x_mov_ri(b, X_RSI, 4096); x_patch32(b, nz, b->len);
    x_mov_rr(b, X_R12, X_RSI);
    x_mov_ri(b, X_RDI, 0); x_mov_ri(b, X_RDX, 3); x_mov_ri(b, X_R10, 0x22);
    x_mov_ri(b, X_R8, (u64)-1); x_mov_ri(b, X_R9, 0); x_mov_ri(b, X_RAX, 9);
    b_u8(b, 0x0F); b_u8(b, 0x05);
    x_mov_ri(b, X_RCX, (u64)-4096); x_alu_rr(b, 0x39, X_RCX, X_RAX);
    size_t mok = x_jcc_ph(b, 7);
    em_call_at(c, c->rt_panic);
    x_patch32(b, mok, b->len);
    x_store(b, X_RBX, 0, X_RAX, 8); x_mov_ri(b, X_RCX, 0);
    x_store(b, X_RBX, 8, X_RCX, 8); x_store(b, X_RBX, 16, X_R12, 8);
    x_pop(b, X_R12); x_pop(b, X_RBX); b_u8(b, 0xC3);

    c->rt_arena_destroy = b->len;
    x_push(b, X_RBX); x_mov_rr(b, X_RBX, X_RDI);
    x_load(b, X_RDI, X_RBX, 0, 8); x_alu_rr(b, 0x85, X_RDI, X_RDI); size_t adn = x_jcc_ph(b, 4);
    x_load(b, X_RSI, X_RBX, 16, 8); x_mov_ri(b, X_RAX, 11); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_mov_ri(b, X_RAX, 0); x_store(b, X_RBX, 0, X_RAX, 8); x_store(b, X_RBX, 8, X_RAX, 8); x_store(b, X_RBX, 16, X_RAX, 8);
    x_patch32(b, adn, b->len); x_pop(b, X_RBX); b_u8(b, 0xC3);

    c->rt_time_now_ns = b->len;
    x_alu_ri32(b, 5, X_RSP, 16);
    x_mov_ri(b, X_RDI, 1); x_mov_rr(b, X_RSI, X_RSP); x_mov_ri(b, X_RAX, 228); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_load(b, X_RAX, X_RSP, 0, 8); x_mov_ri(b, X_RCX, 1000000000ULL);
    x_rex(b, 1, X_RAX, 0, X_RCX); b_u8(b, 0x0F); b_u8(b, 0xAF); b_u8(b, 0xC1);
    x_load(b, X_RDX, X_RSP, 8, 8); x_alu_rr(b, 0x01, X_RAX, X_RDX);
    x_alu_ri32(b, 0, X_RSP, 16); b_u8(b, 0xC3);

    c->rt_fs_write = b->len; x_mov_ri(b, X_RDX, 0x1A4); size_t fwb = x_jmp_ph(b);
    c->rt_fs_write_exec = b->len; x_mov_ri(b, X_RDX, 0x1ED); x_patch32(b, fwb, b->len);
    x_push(b, X_RBP); x_mov_rr(b, X_RBP, X_RSP); x_push(b, X_R12); x_push(b, X_R13); x_push(b, X_R14);
    x_alu_ri32(b, 5, X_RSP, 1048);
    x_mov_rr(b, X_R12, X_RSI); x_mov_rr(b, X_R13, X_RDX);
    x_load(b, X_RSI, X_RDI, 0, 8); x_load(b, X_RCX, X_RDI, 8, 8); x_mov_rr(b, X_RDI, X_RSP);
    b_u8(b, 0xF3); b_u8(b, 0xA4); x_mov_ri(b, X_RAX, 0); x_store(b, X_RDI, 0, X_RAX, 1);
    x_mov_ri(b, X_RDI, (u64)-100); x_mov_rr(b, X_RSI, X_RSP); x_mov_ri(b, X_RDX, 0x241); x_mov_rr(b, X_R10, X_R13);
    x_mov_ri(b, X_RAX, 257); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_alu_rr(b, 0x85, X_RAX, X_RAX); size_t fwf = x_jcc_ph(b, 12);
    x_mov_rr(b, X_R14, X_RAX); x_load(b, X_R13, X_R12, 0, 8); x_load(b, X_R12, X_R12, 8, 8);
    size_t wlp = b->len;
    x_alu_rr(b, 0x85, X_R12, X_R12); size_t wdn = x_jcc_ph(b, 4);
    x_mov_rr(b, X_RDI, X_R14); x_mov_rr(b, X_RSI, X_R13); x_mov_rr(b, X_RDX, X_R12);
    x_mov_ri(b, X_RAX, 1); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_alu_rr(b, 0x85, X_RAX, X_RAX); size_t werr = x_jcc_ph(b, 14);
    x_alu_rr(b, 0x01, X_R13, X_RAX); x_alu_rr(b, 0x29, X_R12, X_RAX);
    size_t wbk = x_jmp_ph(b); x_patch32(b, wbk, wlp);
    x_patch32(b, wdn, b->len); x_patch32(b, werr, b->len);
    x_mov_rr(b, X_RDI, X_R14); x_mov_ri(b, X_RAX, 3); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_mov_ri(b, X_RAX, 1); size_t fwe = x_jmp_ph(b);
    x_patch32(b, fwf, b->len); x_mov_ri(b, X_RAX, 0);
    x_patch32(b, fwe, b->len);
    x_alu_ri32(b, 0, X_RSP, 1048); x_pop(b, X_R14); x_pop(b, X_R13); x_pop(b, X_R12); x_pop(b, X_RBP); b_u8(b, 0xC3);

    c->rt_fs_read = b->len;
    x_push(b, X_RBP); x_mov_rr(b, X_RBP, X_RSP); x_push(b, X_R12); x_push(b, X_R13); x_push(b, X_R14); x_push(b, X_R15);
    x_alu_ri32(b, 5, X_RSP, 1040);
    x_mov_rr(b, X_R12, X_RDI); x_mov_rr(b, X_R13, X_RSI);
    x_load(b, X_RSI, X_RDX, 0, 8); x_load(b, X_RCX, X_RDX, 8, 8); x_mov_rr(b, X_RDI, X_RSP);
    b_u8(b, 0xF3); b_u8(b, 0xA4); x_mov_ri(b, X_RAX, 0); x_store(b, X_RDI, 0, X_RAX, 1);
    x_mov_ri(b, X_RDI, (u64)-100); x_mov_rr(b, X_RSI, X_RSP); x_mov_ri(b, X_RDX, 0); x_mov_ri(b, X_R10, 0);
    x_mov_ri(b, X_RAX, 257); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_alu_rr(b, 0x85, X_RAX, X_RAX); size_t frf = x_jcc_ph(b, 12);
    x_mov_rr(b, X_R14, X_RAX);
    x_mov_rr(b, X_RDI, X_R14); x_mov_ri(b, X_RSI, 0); x_mov_ri(b, X_RDX, 2); x_mov_ri(b, X_RAX, 8); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_mov_rr(b, X_R15, X_RAX);
    x_mov_rr(b, X_RDI, X_R14); x_mov_ri(b, X_RSI, 0); x_mov_ri(b, X_RDX, 0); x_mov_ri(b, X_RAX, 8); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_mov_rr(b, X_RDI, X_R12); x_mov_rr(b, X_RSI, X_R13); x_mov_rr(b, X_RDX, X_R15); x_mov_ri(b, X_RCX, 1);
    em_call_at(c, c->rt_arena_alloc);
    x_mov_rr(b, X_RDI, X_R14); x_load(b, X_RSI, X_R12, 0, 8); x_mov_rr(b, X_RDX, X_R15);
    x_mov_ri(b, X_RAX, 0); b_u8(b, 0x0F); b_u8(b, 0x05);
    x_store(b, X_R12, 8, X_RAX, 8);
    x_mov_rr(b, X_RDI, X_R14); x_mov_ri(b, X_RAX, 3); b_u8(b, 0x0F); b_u8(b, 0x05);
    size_t fre = x_jmp_ph(b);
    x_patch32(b, frf, b->len); x_mov_ri(b, X_RAX, 0); x_store(b, X_R12, 0, X_RAX, 8); x_store(b, X_R12, 8, X_RAX, 8);
    x_patch32(b, fre, b->len);
    x_alu_ri32(b, 0, X_RSP, 1040); x_pop(b, X_R15); x_pop(b, X_R14); x_pop(b, X_R13); x_pop(b, X_R12); x_pop(b, X_RBP); b_u8(b, 0xC3);

    c->rt_os_argc = b->len;
    em_lea_bss(c, X_RAX, 0); x_load(b, X_RAX, X_RAX, 0, 8); b_u8(b, 0xC3);

    c->rt_os_arg = b->len;
    x_push(b, X_R12); x_push(b, X_R13); x_push(b, X_R14); x_push(b, X_R15);
    x_mov_rr(b, X_R12, X_RDI); x_mov_rr(b, X_R13, X_RSI);
    em_lea_bss(c, X_R8, 0); x_load(b, X_R9, X_R8, 0, 8);
    x_alu_rr(b, 0x39, X_R9, X_RDX); size_t aoob = x_jcc_ph(b, 6);
    x_load(b, X_R8, X_R8, 8, 8);
    x_rex(b, 1, X_R14, 0, X_R8); b_u8(b, 0x8B); b_u8(b, 0x34); b_u8(b, 0xD0);
    x_mov_ri(b, X_R15, 0);
    size_t sll = b->len;
    x_mov_rr(b, X_RAX, X_R14); x_alu_rr(b, 0x01, X_RAX, X_R15); x_load(b, X_RAX, X_RAX, 0, 1);
    x_alu_rr(b, 0x85, X_RAX, X_RAX); size_t sld = x_jcc_ph(b, 4);
    x_alu_ri32(b, 0, X_R15, 1); size_t slb = x_jmp_ph(b); x_patch32(b, slb, sll);
    x_patch32(b, sld, b->len);
    x_mov_rr(b, X_RDI, X_R12); x_mov_rr(b, X_RSI, X_R13); x_mov_rr(b, X_RDX, X_R15); x_mov_ri(b, X_RCX, 1);
    em_call_at(c, c->rt_arena_alloc);
    x_load(b, X_RDI, X_R12, 0, 8); x_mov_rr(b, X_RSI, X_R14); x_mov_rr(b, X_RCX, X_R15);
    b_u8(b, 0xF3); b_u8(b, 0xA4);
    size_t aend = x_jmp_ph(b);
    x_patch32(b, aoob, b->len); x_mov_ri(b, X_RAX, 0); x_store(b, X_R12, 0, X_RAX, 8); x_store(b, X_R12, 8, X_RAX, 8);
    x_patch32(b, aend, b->len);
    x_pop(b, X_R15); x_pop(b, X_R14); x_pop(b, X_R13); x_pop(b, X_R12); b_u8(b, 0xC3);

    c->rt_os_run = b->len;
    x_mov_ri(b, X_RAX, 0); b_u8(b, 0xC3);

    c->rt_start = b->len;
    x_load(b, X_RDI, X_RSP, 0, 8); x_lea(b, X_RSI, X_RSP, 8);
    em_lea_bss(c, X_RAX, 0); x_store(b, X_RAX, 0, X_RDI, 8); x_store(b, X_RAX, 8, X_RSI, 8);
    x_alu_ri32(b, 4, X_RSP, -16);
}
