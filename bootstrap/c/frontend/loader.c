#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool is_builtin_mod(const char *m) {
    return !strcmp(m, "mem") || !strcmp(m, "fs") || !strcmp(m, "os") ||
           !strcmp(m, "time") || !strcmp(m, "sync") || !strcmp(m, "gpu");
}

static void src_append(Compiler *c, const char *data, size_t n) {
    if (c->src_len + n + 2 > c->src_cap) {
        size_t nc = c->src_cap ? c->src_cap * 2 : 262144;
        while (nc < c->src_len + n + 2) nc *= 2;
        c->src = (char *)realloc(c->src, nc);
        c->src_cap = nc;
    }
    memcpy(c->src + c->src_len, data, n);
    c->src_len += n;
    c->src[c->src_len++] = '\n';
    c->src[c->src_len]   = 0;
}

void load_file_postorder(Compiler *c, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "bootstrap/c: cannot open '%s'\n", path); exit(1); }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "bootstrap/c: read error\n");
        exit(1);
    }
    buf[sz] = 0;
    fclose(f);

    size_t i = 0;
    while (i < (size_t)sz) {
        size_t ls = i;
        while (i < (size_t)sz && buf[i] != '\n') i++;
        size_t ll = i - ls;
        if (i < (size_t)sz) i++;
        if (ll > 7 && memcmp(buf + ls, "import ", 7) == 0) {
            char mod[128]; size_t ml = 0;
            for (size_t j = 7; j < ll && ml < 120; j++) {
                char ch = buf[ls + j];
                if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                    (ch >= '0' && ch <= '9') || ch == '_' || ch == '/') {
                    mod[ml++] = ch;
                } else break;
            }
            mod[ml] = 0;
            if (ml > 0 && !is_builtin_mod(mod)) {
                bool seen = false;
                for (int k = 0; k < c->nloaded; k++) {
                    if (strcmp(c->loaded_mods[k], mod) == 0) { seen = true; break; }
                }
                if (!seen) {
                    strcpy(c->loaded_mods[c->nloaded++], mod);
                    char child[1200];
                    if (c->root_dir[0]) snprintf(child, sizeof(child), "%s/%s.lang", c->root_dir, mod);
                    else                snprintf(child, sizeof(child), "%s.lang", mod);
                    load_file_postorder(c, child);
                }
            }
        }
    }
    src_append(c, buf, (size_t)sz);
    free(buf);
}
