#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: lang0-c <entry.lang> [-o <out>] [--arch x86_64|arm64|riscv64]\n");
        return 1;
    }
    Compiler *c = (Compiler *)calloc(1, sizeof(Compiler));
    if (!c) { fprintf(stderr, "bootstrap/c: out of memory\n"); return 1; }

#if defined(__aarch64__)
    c->arch = ARCH_ARM64;
#elif defined(__riscv)
    c->arch = ARCH_RV64;
#else
    c->arch = ARCH_X86_64;
#endif

    const char *in_path  = argv[1];
    const char *out_path = "a.out";
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--arch") == 0 && i + 1 < argc) {
            const char *a = argv[++i];
            if (strcmp(a, "x86_64") == 0) c->arch = ARCH_X86_64;
            else if (strcmp(a, "arm64") == 0 || strcmp(a, "aarch64") == 0) c->arch = ARCH_ARM64;
            else if (strcmp(a, "riscv64") == 0 || strcmp(a, "rv64") == 0) c->arch = ARCH_RV64;
            else { fprintf(stderr, "bootstrap/c: unknown arch '%s'\n", a); return 1; }
        } else {
            out_path = argv[i];
        }
    }

    const char *sl = strrchr(in_path, '/');
    if (sl) {
        size_t dl = (size_t)(sl - in_path);
        if (dl >= sizeof(c->root_dir)) dl = sizeof(c->root_dir) - 1;
        memcpy(c->root_dir, in_path, dl);
        c->root_dir[dl] = 0;
    }

    c->line = 1;
    load_file_postorder(c, in_path);
    emit_runtime(c);
    next_tok(c);
    parse_program(c);
    patch_all_and_write_elf(c, out_path);
    return 0;
}
