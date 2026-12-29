#include "common.h"
#include <string.h>

static int type_size(const Compiler *c, Type t) {
    if (t.kind == TY_SLICE_U8 || t.kind == TY_SLICE_I64) return 16;
    if (t.kind == TY_ARENA)  return 24;
    if (t.kind == TY_STRUCT) return c->structs[t.elem_id].size;
    return 8;
}

static bool type_is_agg(Type t) {
    return t.kind == TY_SLICE_U8 || t.kind == TY_SLICE_I64 || t.kind == TY_ARENA || t.kind == TY_STRUCT;
}

static int find_struct(const Compiler *c, const char *name) {
    for (int i = 0; i < c->nstructs; i++) if (strcmp(c->structs[i].name, name) == 0) return i;
    return -1;
}

static int find_const(const Compiler *c, const char *name) {
    for (int i = 0; i < c->nconsts; i++) if (strcmp(c->consts[i].name, name) == 0) return i;
    return -1;
}

static int find_local(const Compiler *c, const char *name) {
    for (int i = c->nlocals - 1; i >= 0; i--) if (strcmp(c->locals[i].name, name) == 0) return i;
    return -1;
}

static int alloc_frame(Compiler *c, int bytes) {
    bytes = (bytes + 7) & ~7;
    c->frame_top += bytes;
    return c->frame_top;
}

static int add_local(Compiler *c, const char *name, Type ty) {
    int id = c->nlocals++;
    copy_id(c->locals[id].name, name);
    c->locals[id].ty = ty;
    c->locals[id].fp_off = alloc_frame(c, type_size(c, ty));
    c->locals[id].scope = c->scope_depth;
    return id;
}

static bool is_type_start(const Compiler *c) {
    if (c->tk == TK_LBR || c->tk == TK_STAR) return true;
    if (c->tk != TK_IDENT) return false;
    if (tok_kw(c, "i64") || tok_kw(c, "u64") || tok_kw(c, "u8") ||
        tok_kw(c, "bool") || tok_kw(c, "ascii")) return true;
    if (find_struct(c, c->tok_s) >= 0) return true;
    size_t p = c->pos;
    while (c->src[p] == ' ' || c->src[p] == '\t') p++;
    if (c->src[p] == '.') {
        p++;
        char rhs[64]; size_t n = 0;
        while (is_id_char(c->src[p]) && n < 63) rhs[n++] = c->src[p++];
        rhs[n] = 0;
        if (strcmp(rhs, "Arena") == 0 || find_struct(c, rhs) >= 0) return true;
    }
    return false;
}

static Type parse_type(Compiler *c) {
    if (c->tk == TK_LBR) {
        next_tok(c); expect(c, TK_RBR);
        if (tok_kw(c, "u8"))  { next_tok(c); return (Type){ TY_SLICE_U8, -1 }; }
        if (tok_kw(c, "i64")) { next_tok(c); return (Type){ TY_SLICE_I64, -1 }; }
        die(c, "unsupported slice element type");
    }
    if (c->tk == TK_STAR) {
        next_tok(c);
        Type inner = parse_type(c);
        if (inner.kind == TY_STRUCT) return (Type){ TY_PTR, inner.elem_id };
        if (inner.kind == TY_ARENA)  return (Type){ TY_PTR, -2 };
        return (Type){ TY_PTR, -1 };
    }
    if (tok_kw(c, "i64"))   { next_tok(c); return (Type){ TY_I64, -1 }; }
    if (tok_kw(c, "u64"))   { next_tok(c); return (Type){ TY_U64, -1 }; }
    if (tok_kw(c, "u8"))    { next_tok(c); return (Type){ TY_U8, -1 }; }
    if (tok_kw(c, "bool"))  { next_tok(c); return (Type){ TY_BOOL, -1 }; }
    if (tok_kw(c, "ascii")) { next_tok(c); return (Type){ TY_SLICE_U8, -1 }; }
    char name[64]; copy_id(name, c->tok_s);
    next_tok(c);
    if (c->tk == TK_DOT) { next_tok(c); copy_id(name, c->tok_s); next_tok(c); }
    if (strcmp(name, "Arena") == 0) return (Type){ TY_ARENA, -1 };
    int sid = find_struct(c, name);
    if (sid >= 0) return (Type){ TY_STRUCT, sid };
    die(c, "unknown type");
    return (Type){ TY_I64, -1 };
}

static Type parse_expr(Compiler *c);
static void parse_block(Compiler *c);

static void emit_builtin_println(Compiler *c, bool with_nl) {
    expect(c, TK_LP);
    int idx = 0;
    while (c->tk != TK_RP && c->tk != TK_EOF) {
        if (idx > 0) {
            em_imm(c, 1); em_mov_from_acc(c, arg_reg(c->arch, 1));
            em_lea_ro(c, arg_reg(c->arch, 0), c->ro_sp);
            em_call_at(c, c->rt_write);
        }
        Type t = parse_expr(c);
        if (t.kind == TY_SLICE_U8) {
            em_push(c);
            em_load_ind(c, 8, 8); em_mov_from_acc(c, arg_reg(c->arch, 1));
            em_pop_to_reg(c, arg_reg(c->arch, 0));
            em_mov_to_acc(c, arg_reg(c->arch, 0)); em_load_ind(c, 0, 8);
            em_mov_from_acc(c, arg_reg(c->arch, 0));
            em_call_at(c, c->rt_write);
        } else if (t.kind == TY_BOOL) {
            em_mov_from_acc(c, arg_reg(c->arch, 0)); em_call_at(c, c->rt_print_bool);
        } else if (t.kind == TY_U64) {
            em_mov_from_acc(c, arg_reg(c->arch, 0)); em_call_at(c, c->rt_print_u64);
        } else {
            em_mov_from_acc(c, arg_reg(c->arch, 0)); em_call_at(c, c->rt_print_i64);
        }
        idx++;
        if (c->tk == TK_COMMA) next_tok(c);
    }
    expect(c, TK_RP);
    if (with_nl) {
        em_imm(c, 1); em_mov_from_acc(c, arg_reg(c->arch, 1));
        em_lea_ro(c, arg_reg(c->arch, 0), c->ro_nl);
        em_call_at(c, c->rt_write);
    }
}

static Type parse_call_args_and_emit(Compiler *c, int fn_id) {
    expect(c, TK_LP);
    int argc = 0;
    while (c->tk != TK_RP && c->tk != TK_EOF) {
        parse_expr(c); em_push(c); argc++;
        if (c->tk == TK_COMMA) next_tok(c);
    }
    expect(c, TK_RP);
    for (int i = argc - 1; i >= 0; i--) em_pop_to_reg(c, arg_reg(c->arch, i));
    em_call_fn(c, fn_id);
    return c->funcs[fn_id].ret;
}

static Type parse_builtin_mod_call(Compiler *c, const char *mod, const char *fn) {
    expect(c, TK_LP);
    if (strcmp(mod, "mem") == 0) {
        if (strcmp(fn, "arena_create") == 0) {
            int tmp = alloc_frame(c, 24);
            parse_expr(c); expect(c, TK_RP);
            em_mov_from_acc(c, arg_reg(c->arch, 1));
            em_addr_fp(c, tmp); em_mov_from_acc(c, arg_reg(c->arch, 0));
            em_call_at(c, c->rt_arena_create);
            em_addr_fp(c, tmp);
            return (Type){ TY_ARENA, -1 };
        }
        if (strcmp(fn, "arena_destroy") == 0) {
            parse_expr(c); expect(c, TK_RP);
            em_mov_from_acc(c, arg_reg(c->arch, 0));
            em_call_at(c, c->rt_arena_destroy);
            return (Type){ TY_VOID, -1 };
        }
        if (strcmp(fn, "alloc_bytes") == 0 || strcmp(fn, "alloc_i64") == 0) {
            bool is_i64 = (strcmp(fn, "alloc_i64") == 0);
            int tmp = alloc_frame(c, 16);
            parse_expr(c); em_push(c); expect(c, TK_COMMA);
            parse_expr(c); em_push(c); expect(c, TK_RP);
            em_pop_to_reg(c, arg_reg(c->arch, 2));
            em_pop_to_reg(c, arg_reg(c->arch, 1));
            em_imm(c, is_i64 ? 8 : 1); em_mov_from_acc(c, arg_reg(c->arch, 3));
            em_addr_fp(c, tmp); em_mov_from_acc(c, arg_reg(c->arch, 0));
            em_call_at(c, c->rt_arena_alloc);
            em_addr_fp(c, tmp);
            return (Type){ is_i64 ? TY_SLICE_I64 : TY_SLICE_U8, -1 };
        }
        if (strcmp(fn, "jit_exec") == 0) {
            parse_expr(c); expect(c, TK_COMMA);
            parse_expr(c); expect(c, TK_COMMA);
            parse_expr(c); expect(c, TK_RP);
            em_imm(c, 0);
            return (Type){ TY_I64, -1 };
        }
    }
    if (strcmp(mod, "fs") == 0) {
        if (strcmp(fn, "read_bytes") == 0) {
            int tmp = alloc_frame(c, 16);
            parse_expr(c); em_push(c); expect(c, TK_COMMA);
            parse_expr(c); em_push(c); expect(c, TK_RP);
            em_pop_to_reg(c, arg_reg(c->arch, 2));
            em_pop_to_reg(c, arg_reg(c->arch, 1));
            em_addr_fp(c, tmp); em_mov_from_acc(c, arg_reg(c->arch, 0));
            em_call_at(c, c->rt_fs_read);
            em_addr_fp(c, tmp);
            return (Type){ TY_SLICE_U8, -1 };
        }
        if (strcmp(fn, "write_file") == 0 || strcmp(fn, "write_exec") == 0) {
            bool ex = (strcmp(fn, "write_exec") == 0);
            parse_expr(c); em_push(c); expect(c, TK_COMMA);
            parse_expr(c); em_push(c); expect(c, TK_RP);
            em_pop_to_reg(c, arg_reg(c->arch, 1));
            em_pop_to_reg(c, arg_reg(c->arch, 0));
            em_call_at(c, ex ? c->rt_fs_write_exec : c->rt_fs_write);
            return (Type){ TY_BOOL, -1 };
        }
    }
    if (strcmp(mod, "os") == 0) {
        if (strcmp(fn, "argc") == 0) { expect(c, TK_RP); em_call_at(c, c->rt_os_argc); return (Type){ TY_U64, -1 }; }
        if (strcmp(fn, "arg") == 0) {
            int tmp = alloc_frame(c, 16);
            parse_expr(c); em_push(c); expect(c, TK_COMMA);
            parse_expr(c); em_push(c); expect(c, TK_RP);
            em_pop_to_reg(c, arg_reg(c->arch, 2));
            em_pop_to_reg(c, arg_reg(c->arch, 1));
            em_addr_fp(c, tmp); em_mov_from_acc(c, arg_reg(c->arch, 0));
            em_call_at(c, c->rt_os_arg);
            em_addr_fp(c, tmp);
            return (Type){ TY_SLICE_U8, -1 };
        }
        if (strcmp(fn, "exit") == 0) {
            parse_expr(c); expect(c, TK_RP);
            em_mov_from_acc(c, arg_reg(c->arch, 0)); em_call_at(c, c->rt_exit);
            return (Type){ TY_VOID, -1 };
        }
        if (strcmp(fn, "run") == 0) {
            parse_expr(c); expect(c, TK_RP);
            em_mov_from_acc(c, arg_reg(c->arch, 0)); em_call_at(c, c->rt_os_run);
            return (Type){ TY_I64, -1 };
        }
    }
    if (strcmp(mod, "time") == 0 && strcmp(fn, "now_ns") == 0) {
        expect(c, TK_RP); em_call_at(c, c->rt_time_now_ns); return (Type){ TY_U64, -1 };
    }
    if (strcmp(mod, "sync") == 0) {
        if (strcmp(fn, "spawn") == 0) {
            char wname[64]; copy_id(wname, c->tok_s); next_tok(c);
            expect(c, TK_COMMA);
            parse_expr(c); expect(c, TK_RP);
            em_mov_from_acc(c, arg_reg(c->arch, 0));
            em_call_fn(c, find_or_add_func(c, wname));
            em_imm(c, 0);
            return (Type){ TY_U64, -1 };
        }
        if (strcmp(fn, "join") == 0) {
            parse_expr(c); expect(c, TK_RP);
            return (Type){ TY_VOID, -1 };
        }
    }
    die(c, "unsupported builtin call");
    return (Type){ TY_I64, -1 };
}

static Type parse_postfix(Compiler *c, Type t) {
    for (;;) {
        if (c->tk == TK_DOT) {
            next_tok(c);
            char fld[64]; copy_id(fld, c->tok_s); next_tok(c);
            if (strcmp(fld, "len") == 0 && (t.kind == TY_SLICE_U8 || t.kind == TY_SLICE_I64)) {
                em_load_ind(c, 8, 8);
                t = (Type){ TY_U64, -1 };
                continue;
            }
            if ((t.kind == TY_STRUCT || t.kind == TY_PTR) && t.elem_id >= 0) {
                StructDef *sd = &c->structs[t.elem_id];
                Field *f = NULL;
                for (int i = 0; i < sd->nfields; i++) if (strcmp(sd->fields[i].name, fld) == 0) { f = &sd->fields[i]; break; }
                if (!f) die(c, "unknown struct field");
                em_add_imm_acc(c, f->off);
                if (!type_is_agg(f->ty)) em_load_ind(c, 0, f->ty.kind == TY_U8 ? 1 : 8);
                t = f->ty;
                continue;
            }
            die(c, "invalid field access");
        }
        if (c->tk == TK_LBR && (t.kind == TY_SLICE_U8 || t.kind == TY_SLICE_I64) &&
            !(c->pos < c->src_len && c->src[c->pos] == ']')) {
            next_tok(c);
            bool is_i64 = (t.kind == TY_SLICE_I64);
            em_push(c);
            parse_expr(c);
            if (c->tk == TK_DOTDOTLT) {
                next_tok(c); em_push(c);
                parse_expr(c); expect(c, TK_RBR);
                int tmp = alloc_frame(c, 16);
                int s_hi = alloc_frame(c, 8), s_lo = alloc_frame(c, 8), s_sl = alloc_frame(c, 8);
                em_store_fp(c, s_hi, 8);
                em_pop_lhs(c); em_store_sec_fp(c, s_lo);
                em_pop_lhs(c); em_store_sec_fp(c, s_sl);
                em_load_fp(c, s_sl, 8); em_load_ind(c, 0, 8); em_push(c);
                em_load_fp(c, s_lo, 8);
                if (is_i64) { em_push(c); em_imm(c, 8); em_pop_lhs(c); em_binop(c, TK_STAR, false); }
                em_pop_lhs(c); em_binop(c, TK_PLUS, false);
                em_store_fp(c, tmp, 8);
                em_load_fp(c, s_hi, 8); em_push(c); em_load_fp(c, s_lo, 8); em_pop_lhs(c); em_binop(c, TK_MINUS, false);
                em_store_fp(c, tmp - 8, 8);
                em_addr_fp(c, tmp);
                continue;
            }
            expect(c, TK_RBR);
            if (is_i64) { em_push(c); em_imm(c, 8); em_pop_lhs(c); em_binop(c, TK_STAR, false); }
            int s_off = alloc_frame(c, 8);
            em_store_fp(c, s_off, 8);
            em_pop_lhs(c);
            em_load_sec_ind0(c);
            em_push(c); em_load_fp(c, s_off, 8); em_pop_lhs(c); em_binop(c, TK_PLUS, false);
            em_load_ind(c, 0, is_i64 ? 8 : 1);
            t = (Type){ is_i64 ? TY_I64 : TY_U8, -1 };
            continue;
        }
        break;
    }
    return t;
}

static Type parse_primary(Compiler *c) {
    if (c->tk == TK_INT) {
        u64 v = c->tok_u; next_tok(c); em_imm(c, v);
        return (Type){ TY_I64, -1 };
    }
    if (c->tk == TK_STR) {
        size_t len = c->tok_len;
        size_t ro_off = ro_add(&c->ro, c->tok_s, len);
        next_tok(c);
        int tmp = alloc_frame(c, 16);
        em_lea_ro(c, arg_reg(c->arch, 0), ro_off);
        em_store_arg_to_fp(c, arg_reg(c->arch, 0), tmp);
        em_imm(c, (u64)len);
        em_store_fp(c, tmp - 8, 8);
        em_addr_fp(c, tmp);
        return parse_postfix(c, (Type){ TY_SLICE_U8, -1 });
    }
    if (c->tk == TK_LP) {
        next_tok(c); Type t = parse_expr(c); expect(c, TK_RP);
        return parse_postfix(c, t);
    }
    if (c->tk == TK_IDENT) {
        if (tok_kw(c, "true"))  { next_tok(c); em_imm(c, 1); return (Type){ TY_BOOL, -1 }; }
        if (tok_kw(c, "false")) { next_tok(c); em_imm(c, 0); return (Type){ TY_BOOL, -1 }; }
        if (tok_kw(c, "println") || tok_kw(c, "print")) {
            bool nl = tok_kw(c, "println"); next_tok(c); emit_builtin_println(c, nl);
            return (Type){ TY_VOID, -1 };
        }
        if (tok_kw(c, "assert")) {
            next_tok(c); expect(c, TK_LP); parse_expr(c); expect(c, TK_RP);
            size_t ok = em_jcond_ph(c, true);
            em_call_at(c, c->rt_panic);
            em_patch_jmp(c, ok, c->code.len);
            return (Type){ TY_VOID, -1 };
        }
        if (tok_kw(c, "i64") || tok_kw(c, "u64") || tok_kw(c, "u8") || tok_kw(c, "ascii")) {
            char cname[16]; strcpy(cname, c->tok_s); next_tok(c);
            expect(c, TK_LP); parse_expr(c); expect(c, TK_RP);
            if (strcmp(cname, "u8") == 0)    { em_mask_u8(c); return (Type){ TY_U8, -1 }; }
            if (strcmp(cname, "u64") == 0)   return (Type){ TY_U64, -1 };
            if (strcmp(cname, "ascii") == 0) return parse_postfix(c, (Type){ TY_SLICE_U8, -1 });
            return (Type){ TY_I64, -1 };
        }

        char name[64]; copy_id(name, c->tok_s); next_tok(c);
        int loc = find_local(c, name);
        if (loc >= 0) {
            Type lt = c->locals[loc].ty;
            if (type_is_agg(lt)) em_addr_fp(c, c->locals[loc].fp_off);
            else                 em_load_fp(c, c->locals[loc].fp_off, lt.kind == TY_U8 ? 1 : 8);
            return parse_postfix(c, lt);
        }
        if (is_builtin_mod(name) && c->tk == TK_DOT) {
            next_tok(c);
            char fn[64]; copy_id(fn, c->tok_s); next_tok(c);
            return parse_postfix(c, parse_builtin_mod_call(c, name, fn));
        }
        if (c->tk == TK_DOT) { next_tok(c); copy_id(name, c->tok_s); next_tok(c); }
        if (c->tk == TK_LP) {
            int fid = find_or_add_func(c, name);
            return parse_postfix(c, parse_call_args_and_emit(c, fid));
        }
        int cid = find_const(c, name);
        if (cid >= 0) { em_imm(c, (u64)c->consts[cid].val); return (Type){ TY_I64, -1 }; }
        die(c, "unknown identifier");
    }
    die(c, "unexpected token in expression");
    return (Type){ TY_I64, -1 };
}

static Type parse_unary(Compiler *c) {
    if (c->tk == TK_MINUS || c->tk == TK_BANG || c->tk == TK_TILDE) {
        TokKind op = c->tk; next_tok(c);
        Type t = parse_unary(c); em_unary(c, op);
        return op == TK_BANG ? (Type){ TY_BOOL, -1 } : t;
    }
    if (c->tk == TK_AMP) {
        next_tok(c);
        int loc = find_local(c, c->tok_s);
        if (loc < 0) die(c, "address-of requires local variable");
        next_tok(c);
        em_addr_fp(c, c->locals[loc].fp_off);
        Type lt = c->locals[loc].ty;
        if (lt.kind == TY_STRUCT) return (Type){ TY_PTR, lt.elem_id };
        if (lt.kind == TY_ARENA)  return (Type){ TY_PTR, -2 };
        return (Type){ TY_PTR, -1 };
    }
    if (c->tk == TK_STAR) {
        next_tok(c); parse_unary(c); em_load_ind(c, 0, 8);
        return (Type){ TY_I64, -1 };
    }
    return parse_primary(c);
}

static Type parse_mul(Compiler *c) {
    Type t = parse_unary(c);
    while (c->tk == TK_STAR || c->tk == TK_SLASH || c->tk == TK_PCT) {
        TokKind op = c->tk; next_tok(c);
        em_push(c); Type rt = parse_unary(c); em_pop_lhs(c);
        bool uns = (t.kind == TY_U64 || rt.kind == TY_U64);
        em_binop(c, op, uns);
        if (uns) t = (Type){ TY_U64, -1 };
    }
    return t;
}

static Type parse_add(Compiler *c) {
    Type t = parse_mul(c);
    while (c->tk == TK_PLUS || c->tk == TK_MINUS) {
        TokKind op = c->tk; next_tok(c);
        em_push(c); Type rt = parse_mul(c); em_pop_lhs(c);
        bool uns = (t.kind == TY_U64 || rt.kind == TY_U64);
        em_binop(c, op, uns);
        if (uns) t = (Type){ TY_U64, -1 };
    }
    return t;
}

static Type parse_shift(Compiler *c) {
    Type t = parse_add(c);
    while (c->tk == TK_SHL || c->tk == TK_SHR) {
        TokKind op = c->tk; next_tok(c);
        em_push(c); parse_add(c); em_pop_lhs(c);
        em_binop(c, op, t.kind == TY_U64);
    }
    return t;
}

static Type parse_bitand(Compiler *c) {
    Type t = parse_shift(c);
    while (c->tk == TK_AMP) { next_tok(c); em_push(c); parse_shift(c); em_pop_lhs(c); em_binop(c, TK_AMP, false); }
    return t;
}

static Type parse_bitxor(Compiler *c) {
    Type t = parse_bitand(c);
    while (c->tk == TK_CARET) { next_tok(c); em_push(c); parse_bitand(c); em_pop_lhs(c); em_binop(c, TK_CARET, false); }
    return t;
}

static Type parse_bitor(Compiler *c) {
    Type t = parse_bitxor(c);
    while (c->tk == TK_PIPE) { next_tok(c); em_push(c); parse_bitxor(c); em_pop_lhs(c); em_binop(c, TK_PIPE, false); }
    return t;
}

static Type parse_cmp(Compiler *c) {
    Type t = parse_bitor(c);
    while (c->tk == TK_EQ || c->tk == TK_NE || c->tk == TK_LT || c->tk == TK_LE || c->tk == TK_GT || c->tk == TK_GE) {
        TokKind op = c->tk; next_tok(c);
        em_push(c); Type rt = parse_bitor(c);
        if (t.kind == TY_SLICE_U8 && (op == TK_EQ || op == TK_NE)) {
            em_mov_from_acc(c, arg_reg(c->arch, 1));
            em_pop_to_reg(c, arg_reg(c->arch, 0));
            em_call_at(c, c->rt_str_eq);
            if (op == TK_NE) em_unary(c, TK_BANG);
        } else {
            em_pop_lhs(c);
            em_binop(c, op, t.kind == TY_U64 || rt.kind == TY_U64);
        }
        t = (Type){ TY_BOOL, -1 };
    }
    return t;
}

static Type parse_and(Compiler *c) {
    Type t = parse_cmp(c);
    while (tok_kw(c, "and")) {
        next_tok(c);
        size_t jf = em_jcond_ph(c, false);
        parse_cmp(c);
        size_t jdone = em_jmp_ph(c);
        em_patch_jmp(c, jf, c->code.len);
        em_imm(c, 0);
        em_patch_jmp(c, jdone, c->code.len);
        t = (Type){ TY_BOOL, -1 };
    }
    return t;
}

static Type parse_expr(Compiler *c) {
    Type t = parse_and(c);
    while (tok_kw(c, "or")) {
        next_tok(c);
        size_t jt = em_jcond_ph(c, true);
        parse_and(c);
        size_t jdone = em_jmp_ph(c);
        em_patch_jmp(c, jt, c->code.len);
        em_imm(c, 1);
        em_patch_jmp(c, jdone, c->code.len);
        t = (Type){ TY_BOOL, -1 };
    }
    return t;
}

static void parse_stmt(Compiler *c) {
    if (tok_kw(c, "if")) {
        next_tok(c);
        size_t end_jmps[128]; int nend = 0;
        parse_expr(c);
        size_t jf = em_jcond_ph(c, false);
        parse_block(c);
        while (tok_kw(c, "elif")) {
            end_jmps[nend++] = em_jmp_ph(c);
            em_patch_jmp(c, jf, c->code.len);
            next_tok(c); parse_expr(c);
            jf = em_jcond_ph(c, false);
            parse_block(c);
        }
        if (tok_kw(c, "else")) {
            end_jmps[nend++] = em_jmp_ph(c);
            em_patch_jmp(c, jf, c->code.len);
            next_tok(c); parse_block(c);
        } else {
            em_patch_jmp(c, jf, c->code.len);
        }
        for (int i = 0; i < nend; i++) em_patch_jmp(c, end_jmps[i], c->code.len);
        return;
    }

    if (tok_kw(c, "while")) {
        next_tok(c);
        int ld = c->loop_depth++;
        c->brk_cnt[ld] = 0; c->cont_cnt[ld] = 0;
        size_t top = c->code.len;
        parse_expr(c);
        size_t jexit = em_jcond_ph(c, false);
        parse_block(c);
        for (int i = 0; i < c->cont_cnt[ld]; i++) em_patch_jmp(c, (size_t)c->cont_stack[ld][i], top);
        em_patch_jmp(c, em_jmp_ph(c), top);
        em_patch_jmp(c, jexit, c->code.len);
        for (int i = 0; i < c->brk_cnt[ld]; i++) em_patch_jmp(c, (size_t)c->brk_stack[ld][i], c->code.len);
        c->loop_depth--;
        return;
    }

    if (tok_kw(c, "for")) {
        next_tok(c);
        char vname[64]; copy_id(vname, c->tok_s); next_tok(c);
        if (!tok_kw(c, "in")) die(c, "expected 'in' in for loop");
        next_tok(c);
        int prev_loc = c->nlocals; c->scope_depth++;
        int iv = add_local(c, vname, (Type){ TY_I64, -1 });
        int lim_off = alloc_frame(c, 8);
        parse_expr(c); em_store_fp(c, c->locals[iv].fp_off, 8);
        expect(c, TK_DOTDOTLT);
        parse_expr(c); em_store_fp(c, lim_off, 8);

        int ld = c->loop_depth++;
        c->brk_cnt[ld] = 0; c->cont_cnt[ld] = 0;
        size_t top = c->code.len;
        em_load_fp(c, c->locals[iv].fp_off, 8); em_push(c);
        em_load_fp(c, lim_off, 8); em_pop_lhs(c); em_binop(c, TK_LT, false);
        size_t jexit = em_jcond_ph(c, false);
        parse_block(c);
        size_t latch = c->code.len;
        for (int i = 0; i < c->cont_cnt[ld]; i++) em_patch_jmp(c, (size_t)c->cont_stack[ld][i], latch);
        em_load_fp(c, c->locals[iv].fp_off, 8); em_add_imm_acc(c, 1); em_store_fp(c, c->locals[iv].fp_off, 8);
        em_patch_jmp(c, em_jmp_ph(c), top);
        em_patch_jmp(c, jexit, c->code.len);
        for (int i = 0; i < c->brk_cnt[ld]; i++) em_patch_jmp(c, (size_t)c->brk_stack[ld][i], c->code.len);
        c->loop_depth--;
        c->scope_depth--; c->nlocals = prev_loc;
        return;
    }

    if (tok_kw(c, "break")) {
        next_tok(c);
        int ld = c->loop_depth - 1;
        c->brk_stack[ld][c->brk_cnt[ld]++] = (int)em_jmp_ph(c);
        return;
    }
    if (tok_kw(c, "continue")) {
        next_tok(c);
        int ld = c->loop_depth - 1;
        c->cont_stack[ld][c->cont_cnt[ld]++] = (int)em_jmp_ph(c);
        return;
    }
    if (tok_kw(c, "return")) {
        next_tok(c);
        if (c->cur_ret.kind != TY_VOID) parse_expr(c);
        em_epilogue(c);
        return;
    }

    if (is_type_start(c)) {
        bool is_cast = false;
        if (c->tk == TK_IDENT) {
            size_t p = c->pos; while (c->src[p] == ' ' || c->src[p] == '\t') p++;
            if (c->src[p] == '(') is_cast = true;
        }
        if (!is_cast) {
            Type ty = parse_type(c);
            char vname[64]; copy_id(vname, c->tok_s); next_tok(c);
            int loc = add_local(c, vname, ty);
            expect(c, TK_ASSIGN);
            if (c->tk == TK_LB) {
                next_tok(c); expect(c, TK_RB);
                em_memzero_fp(c, c->locals[loc].fp_off, type_size(c, ty));
                return;
            }
            parse_expr(c);
            if (type_is_agg(ty)) {
                em_push(c);
                em_addr_fp(c, c->locals[loc].fp_off);
                em_pop_lhs(c);
                em_swap_acc_sec(c);
                em_memcpy_const(c, type_size(c, ty));
            } else {
                em_store_fp(c, c->locals[loc].fp_off, ty.kind == TY_U8 ? 1 : 8);
            }
            return;
        }
    }

    if (c->tk == TK_IDENT && find_local(c, c->tok_s) >= 0) {
        int loc = find_local(c, c->tok_s); next_tok(c);
        Type cur = c->locals[loc].ty;
        if (cur.kind == TY_PTR) em_load_fp(c, c->locals[loc].fp_off, 8);
        else                    em_addr_fp(c, c->locals[loc].fp_off);

        int store_sz = (cur.kind == TY_U8) ? 1 : 8;
        bool is_agg_lval = type_is_agg(cur);
        while (c->tk == TK_DOT || c->tk == TK_LBR) {
            if (c->tk == TK_DOT) {
                next_tok(c);
                char fld[64]; copy_id(fld, c->tok_s); next_tok(c);
                StructDef *sd = &c->structs[cur.elem_id];
                Field *f = NULL;
                for (int i = 0; i < sd->nfields; i++) if (strcmp(sd->fields[i].name, fld) == 0) { f = &sd->fields[i]; break; }
                if (!f) die(c, "unknown field in assignment");
                em_add_imm_acc(c, f->off);
                cur = f->ty;
                store_sz = (cur.kind == TY_U8) ? 1 : 8;
                is_agg_lval = type_is_agg(cur);
            } else {
                next_tok(c);
                bool is_i64 = (cur.kind == TY_SLICE_I64);
                em_load_ind(c, 0, 8); em_push(c);
                parse_expr(c); expect(c, TK_RBR);
                if (is_i64) { em_push(c); em_imm(c, 8); em_pop_lhs(c); em_binop(c, TK_STAR, false); }
                em_pop_lhs(c); em_binop(c, TK_PLUS, false);
                cur = (Type){ is_i64 ? TY_I64 : TY_U8, -1 };
                store_sz = is_i64 ? 8 : 1;
                is_agg_lval = false;
            }
        }
        TokKind aop = c->tk;
        if (aop != TK_ASSIGN && aop != TK_PLUSEQ && aop != TK_MINUSEQ) die(c, "expected assignment operator");
        next_tok(c);
        em_push(c);
        parse_expr(c);
        if (is_agg_lval) {
            em_pop_lhs(c); em_memcpy_const(c, type_size(c, cur));
        } else if (aop == TK_ASSIGN) {
            em_pop_lhs(c); em_store_lhs_ind(c, store_sz);
        } else {
            int s_rhs = alloc_frame(c, 8), s_addr = alloc_frame(c, 8);
            em_store_fp(c, s_rhs, 8);
            em_pop_lhs(c); em_store_sec_fp(c, s_addr);
            em_load_fp(c, s_addr, 8); em_load_ind(c, 0, store_sz); em_push(c);
            em_load_fp(c, s_rhs, 8); em_pop_lhs(c);
            em_binop(c, aop == TK_PLUSEQ ? TK_PLUS : TK_MINUS, cur.kind == TY_U64);
            em_push(c);
            em_load_fp(c, s_addr, 8);
            em_mov_acc_to_sec(c);
            em_pop_to_reg(c, c->arch == ARCH_X86_64 ? X_RAX : (c->arch == ARCH_ARM64 ? A_X0 : R_A0));
            em_store_lhs_ind(c, store_sz);
        }
        return;
    }

    parse_expr(c);
}

static void parse_block(Compiler *c) {
    expect(c, TK_LB);
    int prev = c->nlocals; c->scope_depth++;
    while (c->tk != TK_RB && c->tk != TK_EOF) parse_stmt(c);
    expect(c, TK_RB);
    c->scope_depth--; c->nlocals = prev;
}

void parse_program(Compiler *c) {
    while (c->tk != TK_EOF) {
        if (tok_kw(c, "import")) {
            next_tok(c); next_tok(c);
            while (c->tk == TK_SLASH) { next_tok(c); next_tok(c); }
            continue;
        }
        if (tok_kw(c, "private")) { next_tok(c); continue; }
        if (tok_kw(c, "const")) {
            next_tok(c); parse_type(c);
            char cname[64]; copy_id(cname, c->tok_s); next_tok(c);
            expect(c, TK_ASSIGN);
            bool neg = false; if (c->tk == TK_MINUS) { neg = true; next_tok(c); }
            i64 val = (i64)c->tok_u; if (neg) val = -val;
            next_tok(c);
            int cid = c->nconsts++;
            copy_id(c->consts[cid].name, cname); c->consts[cid].val = val;
            continue;
        }
        if (tok_kw(c, "struct")) {
            next_tok(c);
            int sid = c->nstructs++;
            StructDef *sd = &c->structs[sid];
            copy_id(sd->name, c->tok_s); sd->nfields = 0; sd->size = 0;
            next_tok(c); expect(c, TK_LB);
            while (c->tk != TK_RB && c->tk != TK_EOF) {
                Type ft = parse_type(c);
                Field *f = &sd->fields[sd->nfields++];
                copy_id(f->name, c->tok_s); next_tok(c);
                f->ty = ft; f->off = sd->size;
                sd->size += type_size(c, ft);
            }
            expect(c, TK_RB);
            continue;
        }

        Type ret = { TY_VOID, -1 };
        if (is_type_start(c)) {
            size_t p = c->pos; while (c->src[p] == ' ' || c->src[p] == '\t') p++;
            if (c->tk != TK_IDENT || c->src[p] != '(') ret = parse_type(c);
        }
        char fname[64]; copy_id(fname, c->tok_s); next_tok(c);
        int fid = find_or_add_func(c, fname);
        c->funcs[fid].ret = ret;
        c->funcs[fid].code_off = (int)c->code.len;
        c->funcs[fid].defined = 1;
        c->cur_ret = ret;

        c->nlocals = 0; c->scope_depth = 0; c->frame_top = 0; c->loop_depth = 0;
        size_t pro_p = em_prologue(c);

        expect(c, TK_LP);
        int pidx = 0, agg_locs[16], agg_ptrs[16], nagg = 0;
        while (c->tk != TK_RP && c->tk != TK_EOF) {
            Type pt = parse_type(c);
            char pname[64]; copy_id(pname, c->tok_s); next_tok(c);
            int loc = add_local(c, pname, pt);
            if (type_is_agg(pt)) {
                int ptr_slot = alloc_frame(c, 8);
                em_store_arg_to_fp(c, arg_reg(c->arch, pidx), ptr_slot);
                agg_locs[nagg] = loc; agg_ptrs[nagg] = ptr_slot; nagg++;
            } else {
                em_store_arg_to_fp(c, arg_reg(c->arch, pidx), c->locals[loc].fp_off);
            }
            pidx++;
            if (c->tk == TK_COMMA) next_tok(c);
        }
        expect(c, TK_RP);
        for (int i = 0; i < nagg; i++) {
            int loc = agg_locs[i];
            em_load_fp(c, agg_ptrs[i], 8); em_push(c);
            em_addr_fp(c, c->locals[loc].fp_off);
            em_pop_lhs(c); em_swap_acc_sec(c);
            em_memcpy_const(c, type_size(c, c->locals[loc].ty));
        }

        parse_block(c);
        em_epilogue(c);
        em_patch_prologue(c, pro_p, c->frame_top);
    }
}
