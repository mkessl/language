#ifndef BOOTSTRAP_COMMON_H
#define BOOTSTRAP_COMMON_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef int64_t  i64;
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t  u8;

typedef enum {
    ARCH_X86_64 = 0,
    ARCH_ARM64  = 1,
    ARCH_RV64   = 2
} Arch;

typedef struct { u8 *data; size_t len, cap; } Buf;

typedef enum {
    TY_VOID = 0,
    TY_I64,
    TY_U64,
    TY_U8,
    TY_BOOL,
    TY_PTR,
    TY_SLICE_U8,
    TY_SLICE_I64,
    TY_ARENA,
    TY_STRUCT
} TyKind;

typedef struct { TyKind kind; int elem_id; } Type;
typedef struct { char name[64]; Type ty; int off; } Field;
typedef struct { char name[64]; Field fields[256]; int nfields; int size; } StructDef;
typedef struct { char name[64]; i64 val; } ConstDef;
typedef struct { char name[64]; Type ret; int code_off; int defined; } FuncDef;
typedef struct { char name[64]; Type ty; int fp_off; int scope; } Local;

typedef struct { size_t patch_off; int fn_id; } CallFix;
typedef struct { size_t patch_off; size_t target_off; int reg; } RelFix;

typedef enum {
    TK_EOF = 0, TK_IDENT, TK_INT, TK_STR,
    TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PCT,
    TK_AMP, TK_PIPE, TK_CARET, TK_TILDE, TK_BANG,
    TK_ASSIGN, TK_PLUSEQ, TK_MINUSEQ,
    TK_EQ, TK_NE, TK_LT, TK_LE, TK_GT, TK_GE,
    TK_SHL, TK_SHR, TK_DOT, TK_DOTDOTLT,
    TK_COMMA, TK_LP, TK_RP, TK_LB, TK_RB, TK_LBR, TK_RBR
} TokKind;

typedef struct {
    Arch arch;
    Buf  code;
    Buf  ro;

    char  *src;
    size_t src_len, src_cap;
    char   root_dir[1024];
    char   loaded_mods[128][128];
    int    nloaded;

    size_t  pos;
    int     line;
    TokKind tk;
    char    tok_s[4096];
    size_t  tok_len;
    u64     tok_u;

    StructDef structs[32];
    int       nstructs;
    ConstDef  consts[4096];
    int       nconsts;
    FuncDef   funcs[2048];
    int       nfuncs;

    Type  cur_ret;
    Local locals[512];
    int   nlocals;
    int   scope_depth;
    int   frame_top;
    int   brk_stack[64][64];
    int   brk_cnt[64];
    int   cont_stack[64][64];
    int   cont_cnt[64];
    int   loop_depth;

    CallFix *cfix; size_t ncfix, cap_cfix;
    RelFix  *rfix; size_t nrfix, cap_rfix;
    RelFix  *bfix; size_t nbfix, cap_bfix;

    size_t rt_start, rt_exit, rt_panic, rt_write;
    size_t rt_print_u64, rt_print_i64, rt_print_bool;
    size_t rt_str_eq, rt_arena_create, rt_arena_destroy, rt_arena_alloc;
    size_t rt_fs_read, rt_fs_write, rt_fs_write_exec;
    size_t rt_os_argc, rt_os_arg, rt_os_run, rt_time_now_ns;
    size_t ro_nl, ro_sp;
} Compiler;

/* Registers */
enum { X_RAX=0, X_RCX=1, X_RDX=2, X_RBX=3, X_RSP=4, X_RBP=5, X_RSI=6, X_RDI=7, X_R8=8, X_R9=9, X_R10=10, X_R11=11, X_R12=12, X_R13=13, X_R14=14, X_R15=15 };
enum { A_X0=0, A_X1=1, A_X2=2, A_X3=3, A_X4=4, A_X5=5, A_X6=6, A_X7=7, A_X8=8, A_X9=9, A_X10=10, A_X11=11, A_X12=12, A_X13=13, A_X14=14, A_X15=15, A_X19=19, A_X20=20, A_X21=21, A_X22=22, A_FP=29, A_LR=30, A_SP=31, A_XZR=31 };
enum { ACC_EQ=0, ACC_NE=1, ACC_CS=2, ACC_CC=3, ACC_HI=8, ACC_LS=9, ACC_GE=10, ACC_LT=11, ACC_GT=12, ACC_LE=13 };
enum { R_ZERO=0, R_RA=1, R_SP=2, R_T0=5, R_T1=6, R_T2=7, R_FP=8, R_S1=9, R_A0=10, R_A1=11, R_A2=12, R_A3=13, R_A4=14, R_A5=15, R_A6=16, R_A7=17, R_S2=18, R_S3=19, R_S4=20, R_T3=28, R_T4=29, R_T5=30, R_T6=31 };

/* Core helpers (backend/emit.c) */
void   buf_grow(Buf *b, size_t need);
void   b_u8(Buf *b, u8 v);
void   b_u16(Buf *b, u16 v);
void   b_u32(Buf *b, u32 v);
void   b_u64(Buf *b, u64 v);
void   p_u32(Buf *b, size_t off, u32 v);
size_t ro_add(Buf *ro, const char *s, size_t n);
void   copy_id(char dst[64], const char *src);
void   die(const Compiler *c, const char *msg);
void   add_cfix(Compiler *c, size_t off, int fn_id);
void   add_rfix(Compiler *c, size_t off, size_t ro_off, int reg);
void   add_bfix(Compiler *c, size_t off, size_t bss_off, int reg);
int    find_or_add_func(Compiler *c, const char *name);

/* Frontend */
bool is_builtin_mod(const char *m);
void load_file_postorder(Compiler *c, const char *path);
bool is_id_start(char ch);
bool is_id_char(char ch);
void next_tok(Compiler *c);
bool tok_kw(const Compiler *c, const char *kw);
void expect(Compiler *c, TokKind k);
void parse_program(Compiler *c);

/* Arch encoders (backend/{x64,arm64,rv64}.c) */
void   x_rex(Buf *b, int w, int r, int x, int rb);
void   x_mov_rr(Buf *b, int dst, int src);
void   x_mov_ri(Buf *b, int dst, u64 v);
void   x_load(Buf *b, int dst, int base, i64 off, int sz);
void   x_store(Buf *b, int base, i64 off, int src, int sz);
void   x_lea(Buf *b, int dst, int base, i64 off);
void   x_alu_rr(Buf *b, u8 op, int dst, int src);
void   x_alu_ri32(Buf *b, int ext, int dst, int32_t imm);
void   x_push(Buf *b, int r);
void   x_pop(Buf *b, int r);
size_t x_jmp_ph(Buf *b);
size_t x_jcc_ph(Buf *b, u8 cc);
size_t x_call_ph(Buf *b);
void   x_patch32(Buf *b, size_t p, size_t tgt);
void   x_lea_rip(Buf *b, int dst);
void   emit_runtime_x64(Compiler *c, size_t ro_minus, size_t ro_true, size_t ro_false, size_t ro_panic);

void   a_mov_rr(Buf *b, int d, int s);
void   a_mov_imm(Buf *b, int d, u64 v);
void   a_add_rr(Buf *b, int d, int n, int m);
void   a_sub_rr(Buf *b, int d, int n, int m);
void   a_add_imm(Buf *b, int d, int n, i64 imm);
void   a_ldr(Buf *b, int rt, int rn, i64 off, int sz);
void   a_str(Buf *b, int rt, int rn, i64 off, int sz);
void   a_stp_pre(Buf *b, int r1, int r2);
void   a_ldp_post(Buf *b, int r1, int r2);
void   a_svc(Buf *b, u64 nr);
size_t a_b_ph(Buf *b);
size_t a_bl_ph(Buf *b);
void   a_patch_b(Buf *b, size_t p, size_t tgt, bool is_bl);
size_t a_cbz_ph(Buf *b, int rt, bool nz);
void   a_patch_cbz(Buf *b, size_t p, size_t tgt, int rt, bool nz);
size_t a_bcc_ph(Buf *b, int cc);
void   a_patch_bcc(Buf *b, size_t p, size_t tgt, int cc);
void   emit_runtime_arm64(Compiler *c, size_t ro_minus, size_t ro_true, size_t ro_false, size_t ro_panic);

u32    r_r(u32 f7, int rs2, int rs1, u32 f3, int rd, u32 op);
u32    r_i(i64 imm, int rs1, u32 f3, int rd, u32 op);
u32    r_s(i64 imm, int rs2, int rs1, u32 f3, u32 op);
u32    r_u(i64 imm, int rd, u32 op);
u32    r_b(u32 f3, int rs1, int rs2, i64 off);
u32    r_j(int rd, i64 off);
void   r_addi(Buf *b, int d, int s, i64 imm);
void   r_mv(Buf *b, int d, int s);
void   r_li(Buf *b, int d, i64 v);
void   r_add_imm(Buf *b, int d, int s, i64 imm);
void   r_load(Buf *b, int rd, int base, i64 off, int sz);
void   r_store(Buf *b, int base, i64 off, int rs2, int sz);
void   r_ecall(Buf *b, i64 nr);
size_t r_call_ph(Buf *b);
void   r_patch_call(Buf *b, size_t p, int rd, size_t tgt);
size_t r_jal_ph(Buf *b);
void   r_patch_jal(Buf *b, size_t p, size_t tgt);
void   emit_runtime_rv64(Compiler *c, size_t ro_minus, size_t ro_true, size_t ro_false, size_t ro_panic);

/* Target-independent codegen (backend/emit.c) */
int    arg_reg(Arch a, int i);
void   em_imm(Compiler *c, u64 v);
void   em_push(Compiler *c);
void   em_pop_lhs(Compiler *c);
void   em_pop_to_reg(Compiler *c, int reg);
void   em_addr_fp(Compiler *c, int fp_off);
void   em_load_fp(Compiler *c, int fp_off, int sz);
void   em_store_fp(Compiler *c, int fp_off, int sz);
void   em_store_sec_fp(Compiler *c, int fp_off);
void   em_store_arg_to_fp(Compiler *c, int reg, int fp_off);
void   em_load_ind(Compiler *c, i64 off, int sz);
void   em_load_sec_ind0(Compiler *c);
void   em_store_lhs_ind(Compiler *c, int sz);
void   em_add_imm_acc(Compiler *c, i64 off);
void   em_lea_ro(Compiler *c, int reg, size_t ro_off);
void   em_lea_bss(Compiler *c, int reg, size_t bss_off);
void   em_call_at(Compiler *c, size_t tgt);
void   em_call_fn(Compiler *c, int fn_id);
size_t em_jmp_ph(Compiler *c);
void   em_patch_jmp(Compiler *c, size_t p, size_t tgt);
size_t em_jcond_ph(Compiler *c, bool jump_if_nz);
void   em_memcpy_const(Compiler *c, int nbytes);
void   em_memzero_fp(Compiler *c, int fp_off, int nbytes);
void   em_swap_acc_sec(Compiler *c);
void   em_mov_acc_to_sec(Compiler *c);
void   em_mov_to_acc(Compiler *c, int reg);
void   em_mov_from_acc(Compiler *c, int reg);
void   em_unary(Compiler *c, TokKind op);
void   em_binop(Compiler *c, TokKind op, bool uns);
void   em_mask_u8(Compiler *c);
size_t em_prologue(Compiler *c);
void   em_patch_prologue(Compiler *c, size_t p, int frame_sz);
void   em_epilogue(Compiler *c);
void   emit_runtime(Compiler *c);

/* ELF writer (backend/elf.c) */
void patch_all_and_write_elf(Compiler *c, const char *out_path);

#endif
