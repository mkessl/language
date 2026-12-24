#!/bin/sh
set -eu

mkdir -p build
ARCH="$(uname -m)"
case "$ARCH" in
    aarch64) ARCH="arm64" ;;
esac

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

build_stage0() {
    S0="bootstrap/stage0/$ARCH"
    decode_hex0 "$S0/hex0.hex0" build/hex0
    ./build/hex0 < "$S0/asm0.hex0" > build/asm0 && chmod +x build/asm0
    ./build/asm0 < "$S0/lang0.asm0" > build/lang0 && chmod +x build/lang0
    ./build/lang0 compiler/main.lang build/stage1 && chmod +x build/stage1
    ./build/stage1 build compiler/main.lang -o build/lang
}

build_c() {
    CC="${CC:-cc}"
    "$CC" -std=c99 -O2 -Wall -Wextra -Werror -Ibootstrap/c \
        bootstrap/c/main.c bootstrap/c/frontend/*.c bootstrap/c/backend/*.c -o build/lang0-c
    ./build/lang0-c compiler/main.lang -o build/stage1
    ./build/stage1 build compiler/main.lang -o build/lang
}

build_default() {
    if [ -d "bootstrap/stage0/$ARCH" ]; then
        build_stage0
    else
        build_c
    fi
}

case "${1:-}" in
    "")
        build_default
        echo "Built build/lang ($(wc -c < build/lang) bytes)"
        ;;
    c)
        build_c
        echo "Built build/lang via C99 ($(wc -c < build/lang) bytes)"
        ;;
    fast)
        ./build/lang build compiler/main.lang -o build/lang.tmp
        mv build/lang.tmp build/lang
        echo "Rebuilt build/lang ($(wc -c < build/lang) bytes)"
        ;;
    verify)
        sh bootstrap/verify.sh
        ;;
    test)
        build_default
        sh bootstrap/verify.sh
        sh tests/run.sh build/lang
        ;;
    *)
        echo "Usage: ./build.sh [c|fast|verify|test]" >&2
        exit 1
        ;;
esac
