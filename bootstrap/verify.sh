#!/bin/sh
# Verifies bootstrap chains (stage0, C99-C23, incremental) and the 9/9 cross-arch matrix.
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HOST="$(uname -m)"
case "$HOST" in aarch64) HOST="arm64" ;; esac

TMP="$(mktemp -d -t lang_verify_XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

decode_hex0() {
    LC_ALL=C awk '
        BEGIN { for (i = 0; i < 16; i++) h[substr("0123456789abcdef", i + 1, 1)] = i }
        {
            sub(/[#;].*/, "")
            for (i = 1; i <= NF; i++) {
                s = tolower($i)
                printf "%c", h[substr(s, 1, 1)] * 16 + h[substr(s, 2, 1)]
            }
        }
    ' "$1" > "$2"
    chmod +x "$2"
}

run_for() {
    arch="$1"; shift
    if [ "$arch" = "$HOST" ]; then
        "$@"
    elif [ "$arch" = "arm64" ]; then
        qemu-aarch64 "$@"
    elif [ "$arch" = "riscv64" ]; then
        qemu-riscv64 "$@"
    else
        qemu-x86_64 "$@"
    fi
}

can_run() {
    arch="$1"
    [ "$arch" = "$HOST" ] && return 0
    [ "$arch" = "arm64" ]   && command -v qemu-aarch64 >/dev/null 2>&1 && return 0
    [ "$arch" = "riscv64" ] && command -v qemu-riscv64 >/dev/null 2>&1 && return 0
    [ "$arch" = "x86_64" ]  && command -v qemu-x86_64  >/dev/null 2>&1 && return 0
    return 1
}

target_flag() {
    case "$1" in
        x86_64)  echo "x86_64-linux" ;;
        arm64)   echo "arm64-linux" ;;
        riscv64) echo "riscv64-linux" ;;
    esac
}

echo "=== 1. Stage-0 Zero-C Chains & Incremental Fixed Points ==="
for arch in x86_64 arm64 riscv64; do
    src="$ROOT/bootstrap/stage0/$arch"
    [ -d "$src" ] || continue
    if ! can_run "$arch"; then
        echo "[skip] stage0/$arch (no emulator)"
        continue
    fi
    dir="$TMP/s0_$arch"
    mkdir -p "$dir"

    decode_hex0 "$src/hex0.hex0" "$dir/hex0_seed"
    run_for "$arch" "$dir/hex0_seed" < "$src/hex0.hex0" > "$dir/hex0"
    chmod +x "$dir/hex0"
    cmp -s "$dir/hex0_seed" "$dir/hex0"

    run_for "$arch" "$dir/hex0" < "$src/asm0.hex0" > "$dir/asm0"
    chmod +x "$dir/asm0"
    run_for "$arch" "$dir/asm0" < "$src/lang0.asm0" > "$dir/lang0"
    chmod +x "$dir/lang0"
    run_for "$arch" "$dir/lang0" "$ROOT/compiler/main.lang" "$dir/stage1"
    chmod +x "$dir/stage1"

    tf="$(target_flag "$arch")"
    run_for "$arch" "$dir/stage1" build "$ROOT/compiler/main.lang" --target "$tf" -o "$dir/stage2"
    run_for "$arch" "$dir/stage2" build "$ROOT/compiler/main.lang" --target "$tf" -o "$dir/stage3"
    cmp -s "$dir/stage2" "$dir/stage3"

    cp "$dir/stage2" "$TMP/ref_$arch"
    h="$(sha256sum "$dir/stage2" | awk '{print $1}')"
    printf "[stage0] %-7s stage2==stage3 (%d bytes) sha256=%s\n" "$arch" "$(wc -c < "$dir/stage2")" "$h"
done

echo "=== 2. C99 Bootstrap Chain (clang/gcc x c99/c11/c17/c23) ==="
CSRCS="$ROOT/bootstrap/c/main.c $ROOT/bootstrap/c/frontend/loader.c $ROOT/bootstrap/c/frontend/lexer.c $ROOT/bootstrap/c/frontend/parser.c $ROOT/bootstrap/c/backend/emit.c $ROOT/bootstrap/c/backend/x86_64.c $ROOT/bootstrap/c/backend/arm64.c $ROOT/bootstrap/c/backend/riscv64.c $ROOT/bootstrap/c/backend/elf.c"

for cc in clang gcc; do
    command -v "$cc" >/dev/null 2>&1 || continue
    for std in c99 c11 c17 c23; do
        "$cc" -std="$std" -O2 -Wall -Wextra -Werror -I"$ROOT/bootstrap/c" $CSRCS -o "$TMP/lang0_${cc}_${std}"
        tf="$(target_flag "$HOST")"
        "$TMP/lang0_${cc}_${std}" "$ROOT/compiler/main.lang" --arch "$HOST" -o "$TMP/c1_${cc}_${std}_${HOST}"
        run_for "$HOST" "$TMP/c1_${cc}_${std}_${HOST}" build "$ROOT/compiler/main.lang" --target "$tf" -o "$TMP/c2_${cc}_${std}_${HOST}"
        if [ ! -f "$TMP/ref_$HOST" ]; then cp "$TMP/c2_${cc}_${std}_${HOST}" "$TMP/ref_$HOST"; fi
        cmp -s "$TMP/ref_$HOST" "$TMP/c2_${cc}_${std}_${HOST}"
        printf "[%s:%-5s] %-7s bit-for-bit match\n" "$std" "$cc" "$HOST"
    done
    for arch in x86_64 arm64 riscv64; do
        [ "$arch" = "$HOST" ] && continue
        can_run "$arch" || continue
        tf="$(target_flag "$arch")"
        "$TMP/lang0_${cc}_c99" "$ROOT/compiler/main.lang" --arch "$arch" -o "$TMP/c1_${cc}_${arch}"
        run_for "$arch" "$TMP/c1_${cc}_${arch}" build "$ROOT/compiler/main.lang" --target "$tf" -o "$TMP/c2_${cc}_${arch}"
        run_for "$arch" "$TMP/c2_${cc}_${arch}" build "$ROOT/compiler/main.lang" --target "$tf" -o "$TMP/c3_${cc}_${arch}"
        cmp -s "$TMP/c2_${cc}_${arch}" "$TMP/c3_${cc}_${arch}"
        if [ ! -f "$TMP/ref_$arch" ]; then
            cp "$TMP/c2_${cc}_${arch}" "$TMP/ref_$arch"
            h="$(sha256sum "$TMP/ref_$arch" | awk '{print $1}')"
            printf "[c99:%-5s] %-7s stage2==stage3 (%d bytes) sha256=%s\n" "$cc" "$arch" "$(wc -c < "$TMP/ref_$arch")" "$h"
        else
            cmp -s "$TMP/ref_$arch" "$TMP/c2_${cc}_${arch}"
            printf "[c99:%-5s] %-7s bit-for-bit match\n" "$cc" "$arch"
        fi
    done
done

echo "=== 3. Full Cross-Architecture Matrix ==="
MCNT=0
for harch in x86_64 arm64 riscv64; do
    can_run "$harch" || continue
    [ -f "$TMP/ref_$harch" ] || continue
    for tarch in x86_64 arm64 riscv64; do
        [ -f "$TMP/ref_$tarch" ] || continue
        tf="$(target_flag "$tarch")"
        out="$TMP/mx_${harch}_to_${tarch}"
        run_for "$harch" "$TMP/ref_$harch" build "$ROOT/compiler/main.lang" --target "$tf" -o "$out"
        cmp -s "$TMP/ref_$tarch" "$out"
        MCNT=$((MCNT + 1))
    done
done
echo "[matrix] $MCNT cross-architecture builds matched bit-for-bit"
