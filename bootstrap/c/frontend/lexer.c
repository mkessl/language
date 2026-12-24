#include "common.h"
#include <stdio.h>
#include <string.h>

bool is_id_start(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'; }
bool is_id_char(char ch)  { return is_id_start(ch) || (ch >= '0' && ch <= '9'); }

void next_tok(Compiler *c) {
    for (;;) {
        char ch = c->src[c->pos];
        if (ch == 0) { c->tk = TK_EOF; c->tok_s[0] = 0; c->tok_len = 0; return; }
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            if (ch == '\n') c->line++;
            c->pos++; continue;
        }
        if (ch == '/' && c->src[c->pos + 1] == '/') {
            while (c->src[c->pos] && c->src[c->pos] != '\n') c->pos++;
            continue;
        }
        break;
    }
    char ch = c->src[c->pos];
    char c1 = c->src[c->pos + 1];

    if (is_id_start(ch)) {
        size_t n = 0;
        while (is_id_char(c->src[c->pos]) && n < 255) c->tok_s[n++] = c->src[c->pos++];
        c->tok_s[n] = 0; c->tok_len = n; c->tk = TK_IDENT;
        return;
    }
    if (ch >= '0' && ch <= '9') {
        u64 v = 0;
        if (ch == '0' && (c1 == 'x' || c1 == 'X')) {
            c->pos += 2;
            while (c->src[c->pos]) {
                char d = c->src[c->pos];
                if (d == '_') { c->pos++; continue; }
                if (d >= '0' && d <= '9') v = (v << 4) | (u64)(d - '0');
                else if (d >= 'a' && d <= 'f') v = (v << 4) | (u64)(d - 'a' + 10);
                else if (d >= 'A' && d <= 'F') v = (v << 4) | (u64)(d - 'A' + 10);
                else break;
                c->pos++;
            }
        } else if (ch == '0' && (c1 == 'b' || c1 == 'B')) {
            c->pos += 2;
            while (c->src[c->pos] == '0' || c->src[c->pos] == '1' || c->src[c->pos] == '_') {
                if (c->src[c->pos] != '_') v = (v << 1) | (u64)(c->src[c->pos] - '0');
                c->pos++;
            }
        } else {
            while ((c->src[c->pos] >= '0' && c->src[c->pos] <= '9') || c->src[c->pos] == '_') {
                if (c->src[c->pos] != '_') v = v * 10ULL + (u64)(c->src[c->pos] - '0');
                c->pos++;
            }
        }
        c->tok_u = v; c->tk = TK_INT;
        snprintf(c->tok_s, 32, "%llu", (unsigned long long)v);
        return;
    }
    if (ch == '"') {
        c->pos++; size_t n = 0;
        while (c->src[c->pos] && c->src[c->pos] != '"') {
            char sc = c->src[c->pos++];
            if (sc == '\\' && c->src[c->pos]) {
                char e = c->src[c->pos++];
                if (e == 'n') sc = '\n'; else if (e == 'r') sc = '\r';
                else if (e == 't') sc = '\t'; else if (e == '0') sc = 0;
                else sc = e;
            }
            if (n < sizeof(c->tok_s) - 1) c->tok_s[n++] = sc;
        }
        if (c->src[c->pos] == '"') c->pos++;
        c->tok_s[n] = 0; c->tok_len = n; c->tk = TK_STR;
        return;
    }
    if (ch == '.' && c1 == '.' && c->src[c->pos + 2] == '<') { c->pos += 3; c->tk = TK_DOTDOTLT; strcpy(c->tok_s, "..<"); return; }
    if (ch == '=' && c1 == '=') { c->pos += 2; c->tk = TK_EQ;      strcpy(c->tok_s, "=="); return; }
    if (ch == '!' && c1 == '=') { c->pos += 2; c->tk = TK_NE;      strcpy(c->tok_s, "!="); return; }
    if (ch == '<' && c1 == '=') { c->pos += 2; c->tk = TK_LE;      strcpy(c->tok_s, "<="); return; }
    if (ch == '>' && c1 == '=') { c->pos += 2; c->tk = TK_GE;      strcpy(c->tok_s, ">="); return; }
    if (ch == '<' && c1 == '<') { c->pos += 2; c->tk = TK_SHL;     strcpy(c->tok_s, "<<"); return; }
    if (ch == '>' && c1 == '>') { c->pos += 2; c->tk = TK_SHR;     strcpy(c->tok_s, ">>"); return; }
    if (ch == '+' && c1 == '=') { c->pos += 2; c->tk = TK_PLUSEQ;  strcpy(c->tok_s, "+="); return; }
    if (ch == '-' && c1 == '=') { c->pos += 2; c->tk = TK_MINUSEQ; strcpy(c->tok_s, "-="); return; }
    c->pos++; c->tok_s[0] = ch; c->tok_s[1] = 0; c->tok_len = 1;
    switch (ch) {
        case '+': c->tk = TK_PLUS; break;   case '-': c->tk = TK_MINUS; break;
        case '*': c->tk = TK_STAR; break;   case '/': c->tk = TK_SLASH; break;
        case '%': c->tk = TK_PCT; break;    case '&': c->tk = TK_AMP; break;
        case '|': c->tk = TK_PIPE; break;   case '^': c->tk = TK_CARET; break;
        case '~': c->tk = TK_TILDE; break;  case '!': c->tk = TK_BANG; break;
        case '=': c->tk = TK_ASSIGN; break; case '<': c->tk = TK_LT; break;
        case '>': c->tk = TK_GT; break;     case '.': c->tk = TK_DOT; break;
        case ',': c->tk = TK_COMMA; break;  case '(': c->tk = TK_LP; break;
        case ')': c->tk = TK_RP; break;     case '{': c->tk = TK_LB; break;
        case '}': c->tk = TK_RB; break;     case '[': c->tk = TK_LBR; break;
        case ']': c->tk = TK_RBR; break;
        default: die(c, "unexpected character");
    }
}

bool tok_kw(const Compiler *c, const char *kw) { return c->tk == TK_IDENT && strcmp(c->tok_s, kw) == 0; }
void expect(Compiler *c, TokKind k) { if (c->tk != k) die(c, "unexpected token"); next_tok(c); }
