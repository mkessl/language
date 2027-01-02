#!/bin/sh
# Test suite for lang.
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LANG="${1:?Usage: sh tests/run.sh <lang_bin>}"

TMP="$(mktemp -d -t lang_tests_XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

PASS=0
FAIL=0

ok()  { PASS=$((PASS + 1)); echo "[PASS] $1"; }
bad() { FAIL=$((FAIL + 1)); echo "[FAIL] $1" >&2; }

check_equiv() {
    f="$1"; shift
    b="$(echo "$f" | tr '/.' '__')"
    "$LANG" build "$ROOT/$f" -o "$TMP/${b}.c" >/dev/null
    "$LANG" build "$ROOT/$f" --no-checks -o "$TMP/${b}.u" >/dev/null
    "$TMP/${b}.c" "$@" > "$TMP/${b}.c.out"
    "$TMP/${b}.u" "$@" > "$TMP/${b}.u.out"
    if [ "${SKIP_CMP:-0}" = "1" ]; then
        ok "ran (checked + --no-checks): $f"
    elif cmp -s "$TMP/${b}.c.out" "$TMP/${b}.u.out"; then
        ok "exact match: $f"
    else
        bad "stdout mismatch: $f"
    fi
}

echo "=== 1. Examples & Core Tests ==="
for f in examples/hello.lang examples/mandelbrot.lang tests/core.lang tests/threads.lang tests/ffi.lang tests/modules/main.lang; do
    check_equiv "$f"
done
check_equiv "examples/wc.lang" "$ROOT/README.md"
SKIP_CMP=1 check_equiv "examples/sieve.lang"
SKIP_CMP=1 check_equiv "examples/parallel_sum.lang"

"$LANG" build "$ROOT/tests/asm/main.lang" --asm "$ROOT/tests/asm/math.asm" -o "$TMP/asm_bin" >/dev/null
"$TMP/asm_bin" >/dev/null
ok "asm interop: tests/asm/main.lang"

mkdir -p "$TMP/layout_mod"
cat > "$TMP/layout_mod/sub.lang" << 'EOF'
struct Leaf {
    i64 a
    i64 b
    u8 tag
}
EOF
cat > "$TMP/layout_mod/main.lang" << 'EOF'
import sub

type LeafAlias = sub.Leaf

struct Box<T> {
    T item
    i64 extra
}

struct Outer {
    sub.Leaf first
    Forward mid
    [2]Forward pair
    LeafAlias aliased
    Box<Forward> boxed
    TagUnion u
    i64 sentinel
}

union TagUnion {
    Empty
    Pair Forward
}

struct Forward {
    sub.Leaf leaf
    i64 k
}

main() {
    sub.Leaf l1 = sub.Leaf { a = 11, b = 22, tag = u8(3) }
    sub.Leaf l2 = sub.Leaf { a = 44, b = 55, tag = u8(7) }
    Forward f1 = Forward { leaf = l1, k = 101 }
    Forward f2 = Forward { leaf = l2, k = 202 }
    Outer o = Outer {
        first = l1,
        mid = f1,
        pair = [f1, f2],
        aliased = LeafAlias(l2),
        boxed = Box<Forward> { item = f2, extra = 303 },
        u = TagUnion.Pair(f1),
        sentinel = 999999
    }
    assert(o.first.a == 11 and o.first.b == 22 and o.first.tag == u8(3))
    assert(o.mid.leaf.a == 11 and o.mid.k == 101)
    assert(o.pair[0].k == 101 and o.pair[1].leaf.b == 55 and o.pair[1].k == 202)
    assert(o.boxed.item.leaf.a == 44 and o.boxed.extra == 303)
    assert(o.sentinel == 999999)
    switch o.u {
        TagUnion.Empty { assert(false) }
        TagUnion.Pair(p) { assert(p.leaf.b == 22 and p.k == 101) }
    }
    println("layout_ok")
}
EOF
"$LANG" build "$TMP/layout_mod/main.lang" -o "$TMP/layout_bin" >/dev/null
layout_out="$("$TMP/layout_bin")"
if [ "$layout_out" = "layout_ok" ]; then ok "deferred fixed-point struct/union/cross-module layout"; else bad "deferred layout test failed: $layout_out"; fi

cat > "$TMP/escape_ok.lang" << 'EOF'
import mem

struct Pair {
    i64 a
    i64 b
}

ascii make_str() {
    ascii s = "hello"
    return s
}

[]i64 make_buf(*mem.Arena a, u64 n) {
    []i64 buf = mem.alloc<i64>(a, n)
    for i in 0..<i64(n) { buf[i] = i * 10 }
    return buf
}

[]i64 sub_buf(*mem.Arena a) {
    []i64 buf = make_buf(a, 5)
    []i64 sub = buf[1..3]
    return sub
}

*i64 id_ptr(*i64 p) {
    return p
}

*i64 field_ptr(*Pair p) {
    return &p.b
}

*i64 elem_ptr([]i64 s) {
    return &s[2]
}

*i64 cleared_ptr(*i64 q) {
    i64 local = 99
    *i64 p = &local
    p = q
    return p
}

main() {
    mem.Arena ar = mem.arena_create(65536)
    ascii s = make_str()
    assert(s == "hello")
    []i64 b = make_buf(&ar, 4)
    assert(b.len == 4 and b[3] == 30)
    []i64 sub = sub_buf(&ar)
    assert(sub.len == 3 and sub[0] == 10 and sub[2] == 30)
    i64 x = 77
    assert(*id_ptr(&x) == 77)
    Pair pr = Pair { a = 1, b = 42 }
    assert(*field_ptr(&pr) == 42)
    assert(*elem_ptr(b) == 20)
    assert(*cleared_ptr(&x) == 77)
    println("escape_ok")
}
EOF
"$LANG" build "$TMP/escape_ok.lang" -o "$TMP/escape_ok_bin" >/dev/null
esc_out="$("$TMP/escape_ok_bin")"
if [ "$esc_out" = "escape_ok" ]; then ok "returning valid local ascii, heap slices, and pointers"; else bad "escape_ok test failed: $esc_out"; fi

cat > "$TMP/big_float.lang" << 'EOF'
main() {
    f64 a = 10000000000000000.0
    f64 b = 9007199254740992.0
    f64 c = 10000000000000000000.0
    assert(a / 100000000.0 == 100000000.0)
    assert(b / 1048576.0 == 8589934592.0)
    assert(c / a == 1000.0)
    println("big_float_ok")
}
EOF
"$LANG" build "$TMP/big_float.lang" -o "$TMP/big_float_bin" >/dev/null
bf_out="$("$TMP/big_float_bin")"
if [ "$bf_out" = "big_float_ok" ]; then ok "large float literals (>= 2^53) in parse_f64_bits"; else bad "big_float test failed: $bf_out"; fi

cat > "$TMP/def_ret.lang" << 'EOF'
enum E { Bad }

!E check_ok(i64 x, *i64 cleaned) {
    defer { *cleaned = 1 }
    if x < 0 { return E.Bad }
}

i64 via_if(bool b) {
    if b { return 10 } else { return 20 }
}

i64 via_sw(i64 x) {
    switch x {
        1 { return 100 }
        _ { return 200 }
    }
}

i64 via_inf(i64 x) {
    while true {
        if x > 0 { return x }
        return -x
    }
}

main() {
    i64 cl = 0
    switch check_ok(5, &cl) {
        ok { assert(cl == 1) }
        err(_) { assert(false) }
    }
    assert(via_if(true) == 10 and via_if(false) == 20)
    assert(via_sw(1) == 100 and via_sw(9) == 200)
    assert(via_inf(7) == 7 and via_inf(-3) == 3)
    println("def_ret_ok")
}
EOF
"$LANG" build "$TMP/def_ret.lang" -o "$TMP/def_ret_bin" >/dev/null
dr_out="$("$TMP/def_ret_bin")"
if [ "$dr_out" = "def_ret_ok" ]; then ok "definite return paths and implicit void!Err ok return"; else bad "def_ret test failed: $dr_out"; fi

cat > "$TMP/opt_fold.lang" << 'EOF'
u64 udiv_pow2(u64 x) { return x / u64(16) }
u64 umod_pow2(u64 x) { return x % u64(32) }
i64 fold_ident(i64 x) {
    i64 a = (x & 0) + (0 | x) + (0 ^ x)
    i64 b = (x & x) + (x | x) + (x / 1) + (x % 1)
    i64 c = (x & -1) + (x | -1)
    i64 d = ~0 + (100 / 7) + (100 % 7) + (1 << 5) + (64 >> 3)
    if x == x and !(x < x) and (10 < 20) and (u64(0) < u64(1)) {
        return a + b + c + d
    }
    return -999
}

main() {
    assert(udiv_pow2(u64(255)) == u64(15))
    assert(udiv_pow2(u64(0xFFFF_FFFF_FFFF_FFF0)) == u64(0x0FFF_FFFF_FFFF_FFFF))
    assert(umod_pow2(u64(100)) == u64(4))
    assert(umod_pow2(u64(0xFFFF_FFFF_FFFF_FFFF)) == u64(31))
    assert(fold_ident(10) == (20 + 30 + 9 + (-1 + 14 + 2 + 32 + 8)))
    println("opt_fold_ok")
}
EOF
"$LANG" build "$TMP/opt_fold.lang" -o "$TMP/opt_fold_o2" --ir > "$TMP/opt_fold.ir"
"$LANG" build "$TMP/opt_fold.lang" -O0 -o "$TMP/opt_fold_o0" >/dev/null
of_o2="$("$TMP/opt_fold_o2")"
of_o0="$("$TMP/opt_fold_o0")"
if [ "$of_o2" = "opt_fold_ok" ] && [ "$of_o0" = "opt_fold_ok" ] && ! grep -q "div " "$TMP/opt_fold.ir" && ! grep -q "mod " "$TMP/opt_fold.ir"; then
    ok "IR constant folding, algebraic identities, and unsigned pow2 strength reduction"
else
    bad "opt_fold test failed (o2=$of_o2 o0=$of_o0)"
fi

echo "=== 2. Runtime Traps ==="
expect_trap() {
    name="$1"; src="$2"
    p="$TMP/trap_${name}.lang"
    printf "%s\n" "$src" > "$p"
    "$LANG" build "$p" -o "$TMP/trap_${name}" >/dev/null 2>&1
    set +e
    "$TMP/trap_${name}" >/dev/null 2>"$TMP/trap_${name}.err"
    rc=$?
    set -e
    if [ "$rc" -ne 0 ] && [ "$rc" -lt 128 ] && grep -qi "panic:" "$TMP/trap_${name}.err"; then
        ok "trap '$name' (rc=$rc)"
    else
        bad "trap '$name' failed (rc=$rc)"
    fi
}

expect_trap "assert_false" 'main() { assert(false) }'
expect_trap "i64_add_ovf"  'i64 f(i64 a, i64 b) { return a + b }
main() { println(f(9223372036854775807, 1)) }'
expect_trap "i64_sub_ovf"  'i64 f(i64 a, i64 b) { return a - b }
main() { i64 m = -9223372036854775807 - 1
println(f(m, 1)) }'
expect_trap "i64_mul_ovf"  'i64 f(i64 a, i64 b) { return a * b }
main() { println(f(3037000500, 3037000500)) }'
expect_trap "u64_add_ovf"  'u64 f(u64 a, u64 b) { return a + b }
main() { u64 m = 18446744073709551615
println(f(m, u64(1))) }'
expect_trap "u64_sub_ovf"  'u64 f(u64 a, u64 b) { return a - b }
main() { println(f(u64(0), u64(1))) }'
expect_trap "div_by_zero"  'i64 f(i64 a, i64 b) { return a / b }
main() { println(f(42, 0)) }'
expect_trap "mod_by_zero"  'i64 f(i64 a, i64 b) { return a % b }
main() { println(f(42, 0)) }'
expect_trap "array_oob_hi" 'main() { [4]i64 a = [1, 2, 3, 4]
i64 i = 4
println(a[i]) }'
expect_trap "array_oob_neg" 'main() { [4]i64 a = [1, 2, 3, 4]
i64 i = -1
println(a[i]) }'
expect_trap "slice_bad_rng" 'main() { [4]i64 a = [1, 2, 3, 4]
i64 lo = 3
i64 hi = 1
[]i64 s = a[lo..hi]
println(s.len) }'
expect_trap "bce_hoist_oob" 'import mem
f64 dot([]f64 a, []f64 b) {
    f64 s = 0.0
    for i in 0..<i64(a.len) { s += a[i] * b[i] }
    return s
}
main() {
    mem.Arena ar = mem.arena_create(65536)
    []f64 a = mem.alloc<f64>(&ar, 10)
    []f64 b = mem.alloc<f64>(&ar, 4)
    println(dot(a, b))
}'
expect_trap "scev_gauss_ovf" 'i64 big_sum(i64 n) {
    i64 s = 0
    for i in 0..<n { s += i }
    return s
}
main() { println(big_sum(5_000_000_000)) }'

echo "=== 3. Compile-Fail Checks ==="
expect_fail() {
    name="$1"; src="$2"
    p="$TMP/fail_${name}.lang"
    printf "%s\n" "$src" > "$p"
    set +e
    "$LANG" build "$p" -o "$TMP/fail_${name}" >/dev/null 2>&1
    rc=$?
    set -e
    if [ "$rc" -ne 0 ] && [ "$rc" -lt 128 ]; then
        ok "compile-fail '$name' (rc=$rc)"
    else
        bad "compile-fail '$name' not rejected (rc=$rc)"
    fi
}

expect_fail "semicolon"     'main() { i64 x = 1; }'
expect_fail "escape_local"  '*i64 bad() { i64 x = 42
return &x }
main() { *i64 p = bad() }'
expect_fail "escape_slice"  '[]i64 bad() { [3]i64 a = [1, 2, 3]
return a[0..2] }
main() { []i64 s = bad() }'
expect_fail "escape_ptr_v"  '*i64 bad() { i64 x = 42
*i64 p = &x
return p }
main() { *i64 p = bad() }'
expect_fail "escape_sl_v"   '[]i64 bad() { [3]i64 a = [1, 2, 3]
[]i64 s = a[0..2]
return s }
main() { []i64 s = bad() }'
expect_fail "escape_arr_el" '*i64 bad() { [3]i64 a = [1, 2, 3]
return &a[0] }
main() { *i64 p = bad() }'
expect_fail "escape_arr_lt" '[]i64 bad() { return [1, 2, 3][0..2] }
main() { []i64 s = bad() }'
expect_fail "escape_cond"   '*i64 bad(*i64 q, bool b) { i64 x = 1
*i64 p = q
if b { p = &x }
return p }
main() { i64 v = 0
*i64 r = bad(&v, true) }'
expect_fail "escape_opt"    '?*i64 bad() { i64 x = 1
return &x }
main() { ?*i64 p = bad() }'
expect_fail "escape_pfld"   'struct S { i64 v }
*i64 bad() { S s = S { v = 1 }
*S p = &s
return &p.v }
main() { *i64 p = bad() }'
expect_fail "uninit_var"    'main() { i64 x
println(x) }'
expect_fail "bool_not_int"  'main() { i64 x = true }'
expect_fail "no_impl_conv"  'main() { u64 u = 1
i64 x = u }'
expect_fail "if_non_bool"   'main() { if 1 { println(1) } }'
expect_fail "unknown_ident" 'main() { println(no_such_var) }'
expect_fail "incomplete_sw" 'enum E { A
B }
i64 f(E e) { switch e { E.A { return 1 } } }
main() { println(f(E.A)) }'
expect_fail "gpu_host_io"   'gpu bad([]f32 x) { println(1) }
main() {}'
expect_fail "res_same_ty"   'i64!i64 f() { return 1 }
main() {}'
expect_fail "res_err_mism"  'enum E1 { A }
enum E2 { B }
i64!E1 f1() { return E1.A }
i64!E2 f2() { return f1()? }
main() {}'
expect_fail "res_ignored"   'enum E { A }
!E f() { return E.A }
main() { f() }'
expect_fail "char_empty"    "main() { u8 c = '' }"
expect_fail "char_multi"    "main() { u8 c = 'ab' }"
expect_fail "char_unclosed" "main() { u8 c = 'a }"
expect_fail "char_bad_esc"  "main() { u8 c = '\q' }"
expect_fail "char_no_impl"  "main() { i64 x = 'a' }"
expect_fail "defer_ret"     'main() { defer { return } }'
expect_fail "defer_brk"     'main() { for i in 0..<3 { defer break } }'
expect_fail "defer_nested"  'main() { defer { defer println(1) } }'
expect_fail "defer_empty"   'main() { defer }'
expect_fail "sw_int_nodef"  'main() { i64 x = 1
switch x { 1 { println(1) } } }'
expect_fail "sw_int_after"  'main() { i64 x = 1
switch x { _ { println(0) }
1 { println(1) } } }'
expect_fail "sw_int_tymis"  "main() { i64 x = 1
switch x { 'a' { println(1) }
_ { println(0) } } }"

expect_fail "bit_flt_asgn"  'main() { f64 x = 1.5
x |= 1.0 }'
expect_fail "cyclic_struct" 'struct Bad { i64 x
Bad next }
main() {}'
expect_fail "ascii_add"     'main() { ascii s = "a" + "b"
println(s) }'
expect_fail "ascii_add_eq"  'main() { ascii s = "a"
s += "b" }'
expect_fail "struct_add"    'struct P { i64 x }
main() { P a = P { x = 1 }
P b = P { x = 2 }
P c = a + b }'
expect_fail "bool_add"      'main() { bool b = true + false }'
expect_fail "float_bit_and" 'main() { f64 x = 1.5 & 1.0 }'
expect_fail "float_mod"     'main() { f64 x = 1.5 % 1.0 }'
expect_fail "float_wrap"    'main() { f64 x = 1.5 +% 1.0 }'
expect_fail "neg_ascii"     'main() { ascii s = -"a" }'
expect_fail "neg_bool"      'main() { bool b = -true }'
expect_fail "not_int"       'main() { bool b = !42 }'
expect_fail "bitnot_float"  'main() { f64 x = ~1.5 }'
expect_fail "bitnot_bool"   'main() { bool b = ~true }'
expect_fail "and_int_lhs"   'main() { bool b = 1 and true }'
expect_fail "and_int_rhs"   'main() { bool b = true and 2 }'
expect_fail "or_ascii"      'main() { bool b = "a" or "b" }'
expect_fail "cmp_str_int"   'main() { bool b = "a" == 1 }'
expect_fail "cmp_str_ord"   'main() { bool b = "a" < "b" }'
expect_fail "cmp_struct_eq" 'struct P { i64 x }
main() { P a = P { x = 1 }
P b = P { x = 1 }
bool eq = a == b }'
expect_fail "cmp_bool_ord"  'main() { bool b = true < false }'
expect_fail "cmp_opt_ord"   'main() { ?i64 x = none
bool b = x < none }'
expect_fail "assert_int"    'main() { assert(1) }'
expect_fail "ret_missing"   'i64 f() { return }
main() { println(f()) }'
expect_fail "ret_in_void"   'f() { return 42 }
main() { f() }'
expect_fail "coerce_str_i"  'main() { i64 x = "hello" }'
expect_fail "coerce_i_str"  'main() { ascii s = 42 }'
expect_fail "coerce_f_i"    'main() { i64 x = 3.14 }'
expect_fail "coerce_i_f"    'main() { f64 x = 42 }'
expect_fail "coerce_arrlen" 'main() { [3]i64 a = [1, 2] }'
expect_fail "coerce_struct" 'struct A { i64 x }
struct B { i64 x }
main() { A a = B { x = 1 } }'
expect_fail "coerce_ptr"    'main() { f64 y = 1.0
*i64 p = &y }'
expect_fail "coerce_dist"   'type Meters = i64
main() { Meters m = 42 }'
expect_fail "dup_field"     'struct P { i64 x
i64 x }
main() {}'
expect_fail "dup_enum_var"  'enum E { A
A }
main() {}'
expect_fail "dup_union_var" 'union U { A i64
A f64 }
main() {}'
expect_fail "dup_fn_param"  'i64 f(i64 x, i64 x) { return x }
main() {}'
expect_fail "sw_bad_scrut"  'main() { switch "hi" {} }'
expect_fail "sw_enum_mism"  'enum A { X
Y }
enum B { X }
main() { A a = A.X
switch a { B.X {}
A.Y {} } }'
expect_fail "sw_union_mism" 'union U1 { A
B i64 }
union U2 { A }
main() { U1 u = U1.A
switch u { U2.A {}
U1.B(v) {} } }'
expect_fail "sw_dup_enum"   'enum E { A = 100
B = 200 }
main() { E e = E.A
switch e { E.A {}
E.A {} } }'
expect_fail "sw_dup_opt"    'main() { ?i64 x = none
switch x { none {}
none {}
some(v) {} } }'
expect_fail "sw_void_ok_b"  'enum E { Err }
!E f() { return E.Err }
main() { switch f() { ok(v) {}
err(e) {} } }'
expect_fail "sw_void_u_b"   'union U { Empty
Val i64 }
main() { U u = U.Empty
switch u { U.Empty(x) {}
U.Val(v) {} } }'
expect_fail "sw_bad_bind"   'main() { ?i64 x = none
switch x { none {}
some(123) {} } }'
expect_fail "dup_fn"        'i64 f() { return 1 }
i64 f() { return 2 }
main() { println(f()) }'
expect_fail "dup_struct"    'struct S { i64 a }
struct S { i64 b }
main() {}'
expect_fail "dup_type_kind" 'struct T { i64 a }
enum T { A }
main() {}'
expect_fail "dup_const"     'const i64 K = 1
const i64 K = 2
main() {}'
expect_fail "dup_fn_const"  'const i64 X = 1
i64 X() { return 2 }
main() {}'
expect_fail "dup_tparam"    'struct Box<T, T> { T x }
main() {}'
expect_fail "bad_const"     'const i64 K
main() {}'
expect_fail "str_unterm_nl" 'main() { ascii s = "hello
}'
expect_fail "str_unterm_ef" 'main() { ascii s = "hello'
expect_fail "str_trail_esc" 'main() { ascii s = "hello\'
expect_fail "str_bad_esc"   'main() { ascii s = "\q" }'
expect_fail "hex_empty"     'main() { i64 x = 0x }'
expect_fail "hex_bad_dig"   'main() { i64 x = 0x10g }'
expect_fail "hex_overflow"  'main() { u64 x = 0x1_0000_0000_0000_0000 }'
expect_fail "bin_empty"     'main() { i64 x = 0b }'
expect_fail "bin_bad_dig"   'main() { i64 x = 0b102 }'
expect_fail "bin_overflow"  'main() { u64 x = 0b10000000000000000000000000000000000000000000000000000000000000000 }'
expect_fail "dec_overflow"  'main() { u64 x = 18446744073709551616 }'
expect_fail "dec_bad_sfx"   'main() { i64 x = 123abc }'
expect_fail "dec1_bad_sfx"  'main() { i64 x = 1a }'
expect_fail "flt_bad_sfx"   'main() { f64 x = 1.5f }'
expect_fail "flt_two_dots"  'main() { f64 x = 1.2.3 }'
expect_fail "dup_local"     'main() { i64 x = 1
i64 x = 2 }'
expect_fail "dup_loc_param" 'i64 f(i64 x) { i64 x = 2
return x }
main() { println(f(1)) }'
expect_fail "dup_lit_field" 'struct P { i64 x
i64 y }
main() { P p = P { x = 1, x = 2 } }'
expect_fail "lit_int_conv"  'struct P { i64 x }
main() { u64 u = 1
P p = P { x = u } }'
expect_fail "arr_int_conv"  'main() { u64 u = 1
[2]i64 a = [0, u] }'
expect_fail "un_int_conv"   'union U { A i64 }
main() { u64 u = 1
U x = U.A(u) }'
expect_fail "un_void_call"  'union U { Empty
Val i64 }
main() { U x = U.Empty() }'
expect_fail "for_bad_rng"   'main() { for i in 1.0..<5.0 { println(i) } }'
expect_fail "no_ret_empty"  'i64 f() { i64 x = 1 }
main() { println(f()) }'
expect_fail "no_ret_if"     'i64 f(bool b) { if b { return 1 } }
main() { println(f(true)) }'
expect_fail "no_ret_sw"     'i64 f(i64 x) { switch x { 1 { return 1 }
_ { i64 y = 2 } } }
main() { println(f(1)) }'
expect_fail "no_ret_wbrk"   'i64 f(bool b) { while true { if b { break }
return 1 } }
main() { println(f(false)) }'
printf "private i64 secret() { return 42 }\n" > "$TMP/priv_mod.lang"
printf "import priv_mod\nmain() { println(priv_mod.secret()) }\n" > "$TMP/priv_main.lang"
set +e; "$LANG" build "$TMP/priv_main.lang" -o "$TMP/priv_bin" >/dev/null 2>&1; rc=$?; set -e
if [ "$rc" -ne 0 ] && [ "$rc" -lt 128 ]; then ok "compile-fail 'private_access' (rc=$rc)"; else bad "compile-fail 'private_access'"; fi

printf "main() {\n    i64 x = 1;\n}\n" > "$TMP/loc_main.lang"
set +e; loc_out="$("$LANG" check "$TMP/loc_main.lang" 2>&1)"; rc=$?; set -e
if [ "$rc" -ne 0 ] && echo "$loc_out" | grep -qF "$TMP/loc_main.lang:2:14: error:" && echo "$loc_out" | grep -qF "               ^"; then ok "error location: entry file:line:col + caret"; else bad "error location entry: $loc_out"; fi

printf "i64 f() {\n    i64 x = true\n    return x\n}\n" > "$TMP/loc_mod.lang"
printf "import loc_mod\nmain() { println(loc_mod.f()) }\n" > "$TMP/loc_imp.lang"
set +e; loc_out="$("$LANG" check "$TMP/loc_imp.lang" 2>&1)"; rc=$?; set -e
if [ "$rc" -ne 0 ] && echo "$loc_out" | grep -qF "$TMP/loc_mod.lang:2:17: error:"; then ok "error location: imported module file:line:col"; else bad "error location imported: $loc_out"; fi

echo "=== 4. GPU, Tools & Cross-Targets ==="
for bck in spirv msl ptx wgsl; do
    "$LANG" gpu "$ROOT/examples/gpu.lang" --backend "$bck" -o "$TMP/k.$bck" >/dev/null
    test -s "$TMP/k.$bck"
done
MAGIC="$(od -An -tx4 -N4 "$TMP/k.spirv" | tr -d ' \n')"
if [ "$MAGIC" = "07230203" ]; then ok "GPU 4/4 backends (SPIR-V, MSL, PTX, WGSL)"; else bad "SPIR-V magic: $MAGIC"; fi

DUP_WGSL="$(grep -oE 'var<[^>]+> [A-Za-z0-9_]+' "$TMP/k.wgsl" | sort | uniq -d)"
if [ -z "$DUP_WGSL" ]; then ok "WGSL unique module-scope bindings"; else bad "WGSL duplicates: $DUP_WGSL"; fi

printf 'import gpu\ngpu add64([]i64 a, []f64 b, u32 n) {\n    u32 i = gpu.global_id_x()\n    if i < n {\n        a[i] = a[i] + i64(1)\n        b[i] = b[i] + 1.0\n    }\n}\n' > "$TMP/gpu64.lang"
"$LANG" gpu "$TMP/gpu64.lang" --backend spirv -o "$TMP/gpu64.spv" >/dev/null
if [ "$(od -An -tx4 -N4 "$TMP/gpu64.spv" | tr -d ' \n')" = "07230203" ]; then ok "SPIR-V 64-bit kernel (i64/f64)"; else bad "SPIR-V 64-bit"; fi

printf 'import gpu\ngpu wave([]f32 dst, u32 n) {\n    u32 i = gpu.global_id_x()\n    if i < n {\n        f32 x = f32(i) * 0.01\n        f32 v = gpu.sin(x) + gpu.cos(x) + gpu.sqrt(gpu.abs(x) + 1.0)\n        f32 w = gpu.min(gpu.max(gpu.exp(-gpu.fract(x)), 0.0), gpu.pow(2.0, gpu.floor(x)))\n        if w > 1.0 { dst[i] = gpu.tanh(v) } elif w > 0.5 { dst[i] = gpu.atan2(v, w) } else { dst[i] = v }\n    }\n}\n' > "$TMP/gpumath.lang"
for bck in spirv msl ptx wgsl; do
    "$LANG" gpu "$TMP/gpumath.lang" --backend "$bck" -o "$TMP/gpumath.$bck" >/dev/null
    test -s "$TMP/gpumath.$bck"
done
if [ "$(od -An -tx4 -N4 "$TMP/gpumath.spirv" | tr -d ' \n')" = "07230203" ]; then ok "GPU math intrinsics 4/4 backends (GLSL.std.450 + MSL/PTX/WGSL)"; else bad "GPU math SPIR-V"; fi

python3 - "$TMP/gpularge.lang" << 'PYEOF'
import sys
lines = [
    "import gpu",
    "gpu bigblock([]u32 dst, u32 n) {",
    "    u32 i = gpu.global_id_x()",
    "    if i < n {",
    "        u32 acc = u32(0)",
]
for k in range(1, 110):
    lines.append(f"        acc = acc + u32({k})")
    if k == 40:
        lines.append("        if i == u32(0) {")
        for m in range(1, 12):
            lines.append(f"            acc = acc + u32({m})")
        lines.append("        }")
lines.append("        acc = acc + u32(7777)")
lines.append("        dst[i] = acc")
lines.append("    }")
lines.append("}")
with open(sys.argv[1], "w") as f:
    f.write("\n".join(lines) + "\n")
PYEOF
for bck in spirv msl ptx wgsl; do
    "$LANG" gpu "$TMP/gpularge.lang" --backend "$bck" -o "$TMP/gpularge.$bck" >/dev/null
    test -s "$TMP/gpularge.$bck"
done
if [ "$(od -An -tx4 -N4 "$TMP/gpularge.spirv" | tr -d ' \n')" = "07230203" ] && grep -q "7777" "$TMP/gpularge.wgsl" && grep -q "7777" "$TMP/gpularge.msl" && grep -q "7777" "$TMP/gpularge.ptx"; then
    ok "GPU large block (>110 statements + nested block) emitted without truncation"
else
    bad "GPU large block truncated past 64 statements"
fi

printf "_start:\n    mov rax, 60\n    mov rdi, 42\n    syscall\n" > "$TMP/e42.asm"
"$LANG" asm "$TMP/e42.asm" -o "$TMP/e42" >/dev/null
set +e; "$TMP/e42"; ec=$?; set -e
if [ "$ec" -eq 42 ]; then ok "standalone asm (exit=42)"; else bad "standalone asm exit=$ec"; fi

"$LANG" doc "$ROOT/examples/wc.lang" -o "$TMP/wc.md" >/dev/null
"$LANG" doc "$ROOT/examples/wc.lang" --check "$TMP/wc.md" >/dev/null
sed 's/count_file/count_tampered/' "$TMP/wc.md" > "$TMP/wc_bad.md"
set +e; "$LANG" doc "$ROOT/examples/wc.lang" --check "$TMP/wc_bad.md" >/dev/null 2>&1; rc_t=$?; set -e
if [ "$rc_t" -ne 0 ]; then ok "doc --check (clean=0, tampered=$rc_t)"; else bad "doc --check missed tamper"; fi

TARGETS="x86_64-linux x86_64-windows x86_64-freestanding arm64-linux arm64-freestanding riscv64-linux riscv64-freestanding wasm64-wasi wasm64-freestanding"
TCNT=0
for t in $TARGETS; do
    "$LANG" build "$ROOT/tests/core.lang" --target "$t" -o "$TMP/core_$t" >/dev/null
    test -s "$TMP/core_$t"
    TCNT=$((TCNT + 1))
done
ok "built all $TCNT/9 arch-os targets"

for tgt_f in wasm64-wasi; do
    set +e; "$LANG" build "$ROOT/tests/ffi.lang" --target "$tgt_f" -o "$TMP/rej" >/dev/null 2>&1; rc_u=$?; set -e
    if [ "$rc_u" -ne 0 ] && [ "$rc_u" -lt 128 ]; then ok "rejected unsupported FFI on $tgt_f"; else bad "FFI not rejected on $tgt_f"; fi
done
"$LANG" build "$ROOT/tests/ffi.lang" --target arm64-linux -o "$TMP/ffi_a64" >/dev/null
"$LANG" build "$ROOT/tests/ffi.lang" --target riscv64-linux -o "$TMP/ffi_rv64" >/dev/null
if readelf -l "$TMP/ffi_a64" | grep -q "ld-linux-aarch64.so.1" && readelf -r --use-dynamic "$TMP/ffi_a64" | grep -q "R_AARCH64_GLOB_DA"; then ok "ARM64 dynamic ELF64 C FFI (PT_INTERP + R_AARCH64_GLOB_DAT)"; else bad "ARM64 dynamic ELF64 FFI invalid"; fi
if readelf -l "$TMP/ffi_rv64" | grep -q "ld-linux-riscv64-lp64d.so.1" && readelf -r --use-dynamic "$TMP/ffi_rv64" | grep -q "R_RISCV_64"; then ok "RISC-V 64 dynamic ELF64 C FFI (PT_INTERP + R_RISCV_64)"; else bad "RISC-V 64 dynamic ELF64 FFI invalid"; fi

printf 'import os\nmain() {\n    assert(os.run("exit 0") == 0)\n    assert(os.run("exit 42") == 42)\n}\n' > "$TMP/osrun_t.lang"
cat > "$TMP/fs_ops_t.lang" << 'EOF'
import mem
import fs

bool has_line(ascii s, ascii needle) {
    i64 i = 0
    i64 n = i64(s.len)
    i64 m = i64(needle.len)
    while i <= n {
        i64 j = i
        while j < n and u8(s[j]) != u8(10) { j += 1 }
        if j - i == m {
            bool eq = true
            for k in 0..<m {
                if u8(s[i + k]) != u8(needle[k]) { eq = false }
            }
            if eq { return true }
        }
        i = j + 1
    }
    return false
}

main() {
    mem.Arena a = mem.arena_create(65536)
    ascii d = "fs_ops_sub"
    ascii f1 = "fs_ops_sub/a.txt"
    ascii f2 = "fs_ops_sub/b.txt"
    fs.remove(f1)
    fs.remove(f2)
    fs.remove(d)
    assert(!fs.exists(d))
    assert(fs.mkdir(d))
    assert(fs.exists(d))
    assert(fs.write_file(f1, "hi"))
    assert(fs.write_file(f2, "ok"))
    assert(fs.exists(f1))
    ascii ents = fs.read_dir(&a, d)
    assert(has_line(ents, "a.txt"))
    assert(has_line(ents, "b.txt"))
    assert(!has_line(ents, "."))
    assert(!has_line(ents, ".."))
    assert(fs.remove(f1))
    assert(!fs.exists(f1))
    assert(fs.remove(f2))
    assert(fs.remove(d))
    assert(!fs.exists(d))
    assert(fs.read_dir(&a, d).len == 0)
    println("fs_ops_ok")
}
EOF
"$LANG" build "$TMP/fs_ops_t.lang" -o "$TMP/fs_ops_x64" >/dev/null
(cd "$TMP" && "$TMP/fs_ops_x64" >/dev/null)
ok "x86_64-linux fs.exists/mkdir/remove/read_dir"
cat > "$TMP/os_env_t.lang" << 'EOF'
import mem
import os

main() {
    mem.Arena a = mem.arena_create(65536)
    ascii v = os.getenv(&a, "LANG_TEST_ENV")
    assert(v == "hello_env_42")
    assert(os.getenv(&a, "LANG_NONEXISTENT_XYZ").len == 0)
    ascii cw = os.cwd(&a)
    assert(cw.len > 0)
    println("os_env_ok")
}
EOF
LANG_TEST_ENV=hello_env_42 "$LANG" run "$TMP/os_env_t.lang" >/dev/null
LANG_TEST_ENV=hello_env_42 "$LANG" run --jit "$TMP/os_env_t.lang" >/dev/null
ok "x86_64-linux + JIT os.getenv and os.cwd"
cat > "$TMP/math_t.lang" << 'EOF'
import math

main() {
    assert(math.sqrt(9.0) == 3.0)
    assert(math.sqrt(2.25) == 1.5)
    assert(math.abs(-7.5) == 7.5)
    assert(math.floor(2.7) == 2.0)
    assert(math.floor(-2.3) == -3.0)
    assert(math.floor(-0.1) == -1.0)
    assert(math.ceil(2.3) == 3.0)
    assert(math.ceil(-2.3) == -2.0)
    assert(math.ceil(0.1) == 1.0)
    assert(math.min(3.5, -1.2) == -1.2)
    assert(math.max(3.5, -1.2) == 3.5)
}
EOF
cat > "$TMP/sleep_t.lang" << 'EOF'
import time

main() {
    u64 t0 = time.now_ns()
    time.sleep_ms(10)
    assert(time.now_ns() - t0 >= 5000000)
}
EOF
"$LANG" run "$TMP/math_t.lang" >/dev/null
"$LANG" run --jit "$TMP/math_t.lang" >/dev/null
"$LANG" run "$TMP/sleep_t.lang" >/dev/null
ok "x86_64-linux + JIT math.* and time.sleep_ms"

if command -v qemu-aarch64 >/dev/null 2>&1; then
    qemu-aarch64 "$TMP/core_arm64-linux" > "$TMP/core_a64.out"
    if cmp -s "$TMP/tests_core_lang.c.out" "$TMP/core_a64.out"; then ok "ARM64 QEMU exact match: tests/core.lang"; else bad "ARM64 QEMU mismatch"; fi
    "$LANG" build "$ROOT/examples/hello.lang" --target arm64-linux -o "$TMP/hello_a64" >/dev/null
    qemu-aarch64 "$TMP/hello_a64" > "$TMP/hello_a64.out"
    if cmp -s "$TMP/examples_hello_lang.c.out" "$TMP/hello_a64.out"; then ok "ARM64 QEMU exact match: examples/hello.lang (utf32)"; else bad "ARM64 hello utf32 mismatch"; fi
    "$LANG" build "$TMP/osrun_t.lang" --target arm64-linux -o "$TMP/osrun_a64" >/dev/null
    qemu-aarch64 "$TMP/osrun_a64"
    ok "ARM64 QEMU os.run (exit 0 / 42)"
    "$LANG" build "$ROOT/tests/threads.lang" --target arm64-linux -o "$TMP/threads_a64" >/dev/null
    qemu-aarch64 "$TMP/threads_a64" > "$TMP/threads_a64.out"
    if cmp -s "$TMP/tests_threads_lang.c.out" "$TMP/threads_a64.out"; then ok "ARM64 QEMU exact match: tests/threads.lang"; else bad "ARM64 threads mismatch"; fi
    "$LANG" build "$TMP/fs_ops_t.lang" --target arm64-linux -o "$TMP/fs_ops_a64" >/dev/null
    (cd "$TMP" && qemu-aarch64 "$TMP/fs_ops_a64" >/dev/null)
    ok "ARM64 QEMU fs.exists/mkdir/remove/read_dir"
    "$LANG" build "$TMP/os_env_t.lang" --target arm64-linux -o "$TMP/os_env_a64" >/dev/null
    LANG_TEST_ENV=hello_env_42 qemu-aarch64 "$TMP/os_env_a64" >/dev/null
    ok "ARM64 QEMU os.getenv and os.cwd"
    "$LANG" build "$TMP/math_t.lang" --target arm64-linux -o "$TMP/math_a64" >/dev/null
    qemu-aarch64 "$TMP/math_a64"
    "$LANG" build "$TMP/sleep_t.lang" --target arm64-linux -o "$TMP/sleep_a64" >/dev/null
    qemu-aarch64 "$TMP/sleep_a64"
    ok "ARM64 QEMU math.* and time.sleep_ms"
    printf 'import mem\nimport os\nmain() {\n    mem.Arena a = mem.arena_create(4096)\n    *u8 s = os.cstr(&a, "abc")\n    assert(*s == u8(97))\n}\n' > "$TMP/cstr_t.lang"
    "$LANG" build "$TMP/cstr_t.lang" --target arm64-linux -o "$TMP/cstr_a64" >/dev/null
    qemu-aarch64 "$TMP/cstr_a64"
    ok "ARM64 QEMU os.cstr"
    for tc in div_by_zero i64_add_ovf i64_sub_ovf i64_mul_ovf u64_add_ovf u64_sub_ovf; do
        "$LANG" build "$TMP/trap_${tc}.lang" --target arm64-linux -o "$TMP/${tc}_a64" >/dev/null
        set +e; qemu-aarch64 "$TMP/${tc}_a64" >/dev/null 2>"$TMP/${tc}_a64.err"; rc=$?; set -e
        if [ "$rc" -ne 0 ] && [ "$rc" -lt 128 ] && grep -qi "panic:" "$TMP/${tc}_a64.err"; then ok "ARM64 QEMU trap '$tc'"; else bad "ARM64 trap '$tc' (rc=$rc)"; fi
    done
fi

if command -v qemu-riscv64 >/dev/null 2>&1; then
    qemu-riscv64 "$TMP/core_riscv64-linux" > "$TMP/core_rv64.out"
    if cmp -s "$TMP/tests_core_lang.c.out" "$TMP/core_rv64.out"; then ok "RISC-V 64 QEMU exact match: tests/core.lang"; else bad "RV64 QEMU mismatch"; fi
    "$LANG" build "$ROOT/examples/hello.lang" --target riscv64-linux -o "$TMP/hello_rv64" >/dev/null
    qemu-riscv64 "$TMP/hello_rv64" > "$TMP/hello_rv64.out"
    if cmp -s "$TMP/examples_hello_lang.c.out" "$TMP/hello_rv64.out"; then ok "RISC-V 64 QEMU exact match: examples/hello.lang (utf32)"; else bad "RV64 hello utf32 mismatch"; fi
    "$LANG" build "$TMP/osrun_t.lang" --target riscv64-linux -o "$TMP/osrun_rv64" >/dev/null
    qemu-riscv64 "$TMP/osrun_rv64"
    ok "RISC-V 64 QEMU os.run (exit 0 / 42)"
    "$LANG" build "$ROOT/tests/threads.lang" --target riscv64-linux -o "$TMP/threads_rv64" >/dev/null
    qemu-riscv64 "$TMP/threads_rv64" > "$TMP/threads_rv64.out"
    if cmp -s "$TMP/tests_threads_lang.c.out" "$TMP/threads_rv64.out"; then ok "RISC-V 64 QEMU exact match: tests/threads.lang"; else bad "RV64 threads mismatch"; fi
    "$LANG" build "$TMP/fs_ops_t.lang" --target riscv64-linux -o "$TMP/fs_ops_rv64" >/dev/null
    (cd "$TMP" && qemu-riscv64 "$TMP/fs_ops_rv64" >/dev/null)
    ok "RISC-V 64 QEMU fs.exists/mkdir/remove/read_dir"
    "$LANG" build "$TMP/os_env_t.lang" --target riscv64-linux -o "$TMP/os_env_rv64" >/dev/null
    LANG_TEST_ENV=hello_env_42 qemu-riscv64 "$TMP/os_env_rv64" >/dev/null
    ok "RISC-V 64 QEMU os.getenv and os.cwd"
    "$LANG" build "$TMP/math_t.lang" --target riscv64-linux -o "$TMP/math_rv64" >/dev/null
    qemu-riscv64 "$TMP/math_rv64"
    "$LANG" build "$TMP/sleep_t.lang" --target riscv64-linux -o "$TMP/sleep_rv64" >/dev/null
    qemu-riscv64 "$TMP/sleep_rv64"
    ok "RISC-V 64 QEMU math.* and time.sleep_ms"
    "$LANG" build "$TMP/cstr_t.lang" --target riscv64-linux -o "$TMP/cstr_rv64" >/dev/null
    qemu-riscv64 "$TMP/cstr_rv64"
    ok "RISC-V 64 QEMU os.cstr"
    for tc in div_by_zero i64_add_ovf i64_sub_ovf i64_mul_ovf u64_add_ovf u64_sub_ovf; do
        "$LANG" build "$TMP/trap_${tc}.lang" --target riscv64-linux -o "$TMP/${tc}_rv64" >/dev/null
        set +e; qemu-riscv64 "$TMP/${tc}_rv64" >/dev/null 2>"$TMP/${tc}_rv64.err"; rc=$?; set -e
        if [ "$rc" -ne 0 ] && [ "$rc" -lt 128 ] && grep -qi "panic:" "$TMP/${tc}_rv64.err"; then ok "RISC-V 64 QEMU trap '$tc'"; else bad "RV64 trap '$tc' (rc=$rc)"; fi
    done
fi

if command -v node >/dev/null 2>&1; then
    node -e "const fs=require('fs'),{WASI}=require('wasi');const w=new WASI({version:'preview1',args:['t']});WebAssembly.instantiate(fs.readFileSync('$TMP/core_wasm64-wasi'),w.getImportObject()).then(r=>w.start(r.instance));" >/dev/null 2>&1
    ok "WASM64 live on Node (tests/core.lang)"
    "$LANG" build "$TMP/math_t.lang" --target wasm64-wasi -o "$TMP/math.wasm" >/dev/null
    node -e "const fs=require('fs'),{WASI}=require('wasi');const w=new WASI({version:'preview1',args:['t']});WebAssembly.instantiate(fs.readFileSync('$TMP/math.wasm'),w.getImportObject()).then(r=>w.start(r.instance));" >/dev/null 2>&1
    ok "WASM64 live on Node (math.*)"
    cat > "$TMP/wasi_args.lang" << 'EOF'
import mem
import os
main() {
    mem.Arena a = mem.arena_create(65536)
    assert(os.argc() == 3)
    ascii a0 = os.arg(&a, 0)
    ascii a1 = os.arg(&a, 1)
    ascii a2 = os.arg(&a, 2)
    ascii a3 = os.arg(&a, 3)
    assert(a0 == "prog" and a1 == "hello" and a2 == "42" and a3.len == 0)
    println(a1, a2)
}
EOF
    "$LANG" build "$TMP/wasi_args.lang" --target wasm64-wasi -o "$TMP/wasi_args.wasm" >/dev/null
    wasi_out="$(node -e "const fs=require('fs'),{WASI}=require('wasi');const w=new WASI({version:'preview1',args:['prog','hello','42']});WebAssembly.instantiate(fs.readFileSync('$TMP/wasi_args.wasm'),w.getImportObject()).then(r=>w.start(r.instance));" 2>/dev/null)"
    if [ "$wasi_out" = "hello 42" ]; then ok "WASM64 WASI CLI args (os.argc/os.arg)"; else bad "WASM64 WASI args mismatch: $wasi_out"; fi
    "$LANG" build "$ROOT/examples/wc.lang" --target wasm64-wasi -o "$TMP/wc_wasi.wasm" >/dev/null
    node -e "const fs=require('fs'),{WASI}=require('wasi');const w=new WASI({version:'preview1',args:['wc','$ROOT/README.md'],preopens:{'/':'/'}});WebAssembly.instantiate(fs.readFileSync('$TMP/wc_wasi.wasm'),w.getImportObject()).then(r=>w.start(r.instance));" 2>/dev/null > "$TMP/wc_wasi.out"
    if cmp -s "$TMP/examples_wc_lang.c.out" "$TMP/wc_wasi.out"; then ok "WASM64 WASI file I/O + CLI args (examples/wc.lang)"; else bad "WASM64 WASI wc mismatch"; fi
    cat > "$TMP/wasi_fs.lang" << 'EOF'
import mem
import fs
import os
main() {
    mem.Arena a = mem.arena_create(65536)
    ascii p = os.arg(&a, 1)
    assert(fs.write_file(p, "wasi file io 123\n"))
    ascii got = fs.read_file(&a, p)
    assert(got == "wasi file io 123\n")
    ascii missing = fs.read_file(&a, "/tmp/no_such_wasi_file_xyz")
    assert(missing.len == 0)
    println("wasi_fs_ok")
}
EOF
    "$LANG" build "$TMP/wasi_fs.lang" --target wasm64-wasi -o "$TMP/wasi_fs.wasm" >/dev/null
    wasi_fs_out="$(node -e "const fs=require('fs'),{WASI}=require('wasi');const w=new WASI({version:'preview1',args:['t','$TMP/wasi_rt.txt'],preopens:{'/':'/'}});WebAssembly.instantiate(fs.readFileSync('$TMP/wasi_fs.wasm'),w.getImportObject()).then(r=>w.start(r.instance));" 2>/dev/null)"
    if [ "$wasi_fs_out" = "wasi_fs_ok" ]; then ok "WASM64 WASI fs.write_file/fs.read_file round-trip"; else bad "WASM64 WASI fs round-trip mismatch: $wasi_fs_out"; fi
fi
if "$LANG" check "$ROOT/compiler/main.lang" >/dev/null; then ok "fast lang check (compiler/main.lang)"; else bad "lang check failed"; fi
set +e
"$LANG" check "$ROOT/examples/hello.lang" --unknown-flag >/dev/null 2>&1; rc_uf=$?
"$LANG" build "$ROOT/examples/hello.lang" -o >/dev/null 2>&1; rc_mo=$?
"$LANG" gpu "$ROOT/examples/gpu.lang" --backend bogus >/dev/null 2>&1; rc_gb=$?
"$LANG" build "$ROOT/examples/hello.lang" --jit >/dev/null 2>&1; rc_bj=$?
"$LANG" run "$ROOT/examples/hello.lang" --target x86_64-linux >/dev/null 2>&1; rc_rt=$?
"$LANG" check "$ROOT/examples/hello.lang" -o "$TMP/no_out" >/dev/null 2>&1; rc_co=$?
"$LANG" run --jit >/dev/null 2>&1; rc_rj=$?
set -e
if [ "$rc_uf" -ne 0 ] && [ "$rc_uf" -lt 128 ] && [ "$rc_mo" -ne 0 ] && [ "$rc_mo" -lt 128 ] && [ "$rc_gb" -ne 0 ] && [ "$rc_gb" -lt 128 ] && [ "$rc_bj" -ne 0 ] && [ "$rc_bj" -lt 128 ] && [ "$rc_rt" -ne 0 ] && [ "$rc_rt" -lt 128 ] && [ "$rc_co" -ne 0 ] && [ "$rc_co" -lt 128 ] && [ "$rc_rj" -ne 0 ] && [ "$rc_rj" -lt 128 ]; then ok "rejects unknown CLI flags, bad --backend, and mismatched subcommand options"; else bad "CLI flag validation failed (uf=$rc_uf mo=$rc_mo gb=$rc_gb bj=$rc_bj rt=$rc_rt co=$rc_co rj=$rc_rj)"; fi
"$LANG" run "$ROOT/examples/mandelbrot.lang" -O0 > "$TMP/par_run1.out" &
p1=$!
"$LANG" run "$ROOT/examples/hello.lang" -O0 > "$TMP/par_run2.out" &
p2=$!
wait "$p1"; r1=$?
wait "$p2"; r2=$?
if [ "$r1" -eq 0 ] && [ "$r2" -eq 0 ] && cmp -s "$TMP/examples_mandelbrot_lang.c.out" "$TMP/par_run1.out" && cmp -s "$TMP/examples_hello_lang.c.out" "$TMP/par_run2.out" && [ -z "$(ls /tmp/lang_run_* 2>/dev/null)" ]; then ok "parallel lang run uses unique temp binaries and cleans up"; else bad "parallel lang run failed (r1=$r1 r2=$r2)"; fi
"$LANG" run "$ROOT/examples/wc.lang" -- "$ROOT/README.md" > "$TMP/run_wc.out"
if cmp -s "$TMP/examples_wc_lang.c.out" "$TMP/run_wc.out"; then ok "lang run -- CLI args (examples/wc.lang)"; else bad "lang run -- wc mismatch"; fi
cat > "$TMP/run_args.lang" << 'EOF'
import mem
import os
main() {
    mem.Arena a = mem.arena_create(65536)
    assert(os.argc() == 4)
    assert(os.arg(&a, 1) == "hello world")
    assert(os.arg(&a, 2) == "it's")
    assert(os.arg(&a, 3) == "$RAW")
    println("run_args_ok")
}
EOF
run_args_out="$("$LANG" run "$TMP/run_args.lang" -O0 -- "hello world" "it's" '$RAW')"
if [ "$run_args_out" = "run_args_ok" ]; then ok "lang run -- quoted args with spaces/quotes/dollar"; else bad "lang run -- quoted args mismatch: $run_args_out"; fi
"$LANG" run --jit "$ROOT/examples/mandelbrot.lang" -O0 > "$TMP/jit_mandel.out"
if cmp -s "$TMP/examples_mandelbrot_lang.c.out" "$TMP/jit_mandel.out"; then ok "lang run --jit (examples/mandelbrot.lang)"; else bad "lang run --jit mandelbrot mismatch"; fi
jit_core_out="$("$LANG" run --jit "$ROOT/tests/core.lang")"
if [ "$jit_core_out" = "core_ok" ]; then ok "lang run --jit (tests/core.lang)"; else bad "lang run --jit core mismatch: $jit_core_out"; fi
"$LANG" run --jit "$ROOT/tests/threads.lang" >/dev/null
ok "lang run --jit (tests/threads.lang)"
jit_args_out="$("$LANG" run --jit "$TMP/run_args.lang" -O0 -- "hello world" "it's" '$RAW')"
if [ "$jit_args_out" = "run_args_ok" ]; then ok "lang run --jit -- CLI args forwarding"; else bad "lang run --jit args mismatch: $jit_args_out"; fi

if command -v wine >/dev/null 2>&1; then
    WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/core_x86_64-windows" >/dev/null 2>&1
    "$LANG" build "$ROOT/tests/threads.lang" --target x86_64-windows -o "$TMP/threads.exe" >/dev/null
    WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/threads.exe" >/dev/null 2>&1
    ok "Windows PE32+ live under Wine (core, threads)"
    "$LANG" build "$ROOT/examples/wc.lang" --target x86_64-windows -o "$TMP/wc.exe" >/dev/null
    WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/wc.exe" "$ROOT/README.md" 2>/dev/null | tr -d '\r' > "$TMP/wc_win.out"
    if cmp -s "$TMP/examples_wc_lang.c.out" "$TMP/wc_win.out"; then ok "Windows PE32+ file I/O + CLI args (examples/wc.lang)"; else bad "Windows wc mismatch"; fi
    "$LANG" build "$ROOT/compiler/main.lang" --target x86_64-windows -o "$TMP/lang.exe" >/dev/null
    WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/lang.exe" build "$ROOT/compiler/main.lang" -o "$TMP/lang2.exe" >/dev/null 2>&1
    if cmp -s "$TMP/lang.exe" "$TMP/lang2.exe"; then ok "Windows PE32+ bit-for-bit self-hosting (lang.exe == lang2.exe)"; else bad "Windows self-hosting mismatch"; fi
    (cd "$TMP" && WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/lang.exe" run "$ROOT/examples/hello.lang" 2>/dev/null | tr -d '\r' > "$TMP/hello_win_run.out")
    if cmp -s "$TMP/examples_hello_lang.c.out" "$TMP/hello_win_run.out"; then ok "Windows PE32+ lang.exe run (utf32)"; else bad "Windows lang.exe run mismatch"; fi
    "$LANG" build "$TMP/trap_assert_false.lang" --target x86_64-windows -o "$TMP/win_trap.exe" >/dev/null
    set +e; WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/win_trap.exe" >/dev/null 2>"$TMP/win_trap.err"; wrc=$?; set -e
    if [ "$wrc" -ne 0 ] && grep -qi "panic:" "$TMP/win_trap.err"; then ok "Windows PE32+ trap stderr under Wine"; else bad "Windows trap under Wine"; fi
    "$LANG" build "$TMP/fs_ops_t.lang" --target x86_64-windows -o "$TMP/fs_ops.exe" >/dev/null
    (cd "$TMP" && WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/fs_ops.exe" >/dev/null 2>&1)
    ok "Windows PE32+ fs.exists/mkdir/remove/read_dir under Wine"
    "$LANG" build "$TMP/os_env_t.lang" --target x86_64-windows -o "$TMP/os_env.exe" >/dev/null
    LANG_TEST_ENV=hello_env_42 WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/os_env.exe" >/dev/null 2>&1
    ok "Windows PE32+ os.getenv and os.cwd under Wine"
    "$LANG" build "$TMP/math_t.lang" --target x86_64-windows -o "$TMP/math.exe" >/dev/null
    WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/math.exe" >/dev/null 2>&1
    "$LANG" build "$TMP/sleep_t.lang" --target x86_64-windows -o "$TMP/sleep.exe" >/dev/null
    WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/sleep.exe" >/dev/null 2>&1
    ok "Windows PE32+ math.* and time.sleep_ms under Wine"
    cat > "$TMP/win_ffi.lang" << 'EOF'
import mem
import os

extern "msvcrt.dll" u64 strlen(*u8 s)
extern "msvcrt.dll" f64 sqrt(f64 x)
extern "msvcrt.dll" f64 cos(f64 x)
extern "kernel32.dll" u32 GetCurrentProcessId()

main() {
    mem.Arena a = mem.arena_create(4096)
    *u8 s = os.cstr(&a, "Hello Win64 PE32+ DLL FFI!")
    assert(strlen(s) == 26)
    assert(sqrt(81.0) == 9.0)
    assert(cos(0.0) == 1.0)
    assert(GetCurrentProcessId() > u32(0))
    println("win_ffi_ok")
}
EOF
    "$LANG" build "$TMP/win_ffi.lang" --target x86_64-windows -o "$TMP/win_ffi.exe" >/dev/null
    win_ffi_out="$(WINEPREFIX="$TMP/wpfx" WINEDEBUG=-all wine "$TMP/win_ffi.exe" 2>/dev/null | tr -d '\r')"
    if [ "$win_ffi_out" = "win_ffi_ok" ]; then ok "Windows PE32+ dynamic DLL FFI (msvcrt.dll + kernel32.dll) under Wine"; else bad "Windows DLL FFI mismatch: $win_ffi_out"; fi
fi

echo "=== 5. Fuzzer ==="
# Growable compiler buffer stress test (>32 modules, >1 MiB source, >262k tokens, >128 KiB rodata)
mkdir -p "$TMP/grow_mod"
grow_exp="$(python3 - "$TMP/grow_mod" << 'PY'
import os, sys
d = sys.argv[1]
pad = "a" * 200
expected = 0
for m in range(36):
    lines = []
    for k in range(25):
        sval = f"{pad}_{m}_{k}"
        expected += 1 + len(sval) + 30
        lines.append(f'i64 f_{m}_{k}(i64 x) {{')
        lines.append(f'    ascii s = "{sval}"')
        lines.append(f'    i64 acc = x + i64(s.len)')
        for j in range(30):
            lines.append(f'    acc = acc + {j} - {j} + 1')
        lines.append('    return acc')
        lines.append('}')
    with open(os.path.join(d, f'm{m}.lang'), 'w') as f:
        f.write('\n'.join(lines) + '\n')
main_lines = [f'import m{m}' for m in range(36)]
main_lines.append('main() {')
main_lines.append('    i64 total = 0')
for m in range(36):
    for k in range(25):
        main_lines.append(f'    total += m{m}.f_{m}_{k}(1)')
main_lines.append('    println(total)')
main_lines.append('}')
with open(os.path.join(d, 'main.lang'), 'w') as f:
    f.write('\n'.join(main_lines) + '\n')
print(expected)
PY
)"
"$LANG" build "$TMP/grow_mod/main.lang" -O0 -o "$TMP/grow_bin" >/dev/null
grow_out="$("$TMP/grow_bin")"
if [ "$grow_out" = "$grow_exp" ]; then ok "growable compiler buffers (36 modules, >1 MiB src, >262k tokens)"; else bad "growable buffers test failed: got=$grow_out exp=$grow_exp"; fi
"$LANG" build "$ROOT/tests/core.lang" -O0 -o "$TMP/core_o0" >/dev/null
"$TMP/core_o0" > "$TMP/core_o0.out"
if cmp -s "$TMP/tests_core_lang.c.out" "$TMP/core_o0.out"; then ok "-O0 fast compile (tests/core.lang)"; else bad "-O0 tests/core.lang mismatch"; fi
"$LANG" build "$ROOT/compiler/main.lang" -O0 -o "$TMP/lang_o0" >/dev/null
"$TMP/lang_o0" build "$ROOT/examples/wc.lang" -O0 -o "$TMP/wc_o0" >/dev/null
"$TMP/wc_o0" "$ROOT/README.md" > "$TMP/wc_o0.out"
if cmp -s "$TMP/examples_wc_lang.c.out" "$TMP/wc_o0.out"; then ok "-O0 self-compiled compiler (examples/wc.lang)"; else bad "-O0 self-compiled wc mismatch"; fi
"$LANG" build "$ROOT/tests/fuzz.lang" -o "$TMP/fuzz" >/dev/null
"$TMP/fuzz" "$LANG" "$ROOT/tests" 150 300
ok "native .lang differential + crash fuzzer"

echo "=== SUMMARY: $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
