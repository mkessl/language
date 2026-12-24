// Separate x86-64 assembly module (zero inline asm inside .lang).
// SysV AMD64 ABI: args in rdi, rsi, rdx; return in rax.

asm_fma:
    mov rax, rdi
    imul rax, rsi
    add rax, rdx
    ret

asm_sum_to:
    xor rax, rax
    mov rcx, rdi
loop_top:
    cmp rcx, 0
    jle loop_done
    add rax, rcx
    dec rcx
    jmp loop_top
loop_done:
    ret
