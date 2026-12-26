/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding AMD64 entry used in both a PE and a thin Mach-O. */
.text
    movabs $0x140002000,%rsi
    mov $(2147483648 / STRIDE),%ecx
    mov %ecx,%edx
1:
#ifdef FROM_FILE
    add (%rsi),%eax
#else
    mov %ecx,(%rsi)
#ifdef K11_SWAP
    mov %ecx,4092(%rsi)
#endif
#endif
    add $STRIDE,%rsi
    dec %ecx
    jnz 1b
#ifdef FROM_FILE
    cmp $42,%eax
    jne 3f
#else
2:
    sub $STRIDE,%rsi
    inc %ecx
    cmp %ecx,(%rsi)
    jne 3f
#ifdef K11_SWAP
    cmp %ecx,4092(%rsi)
    jne 3f
#endif
    cmp %ecx,%edx
    jne 2b
    /* Unaligned scalar and vector reads across a page boundary. */
    movabs $0x1122334455667788,%rax
    mov %rax,4093(%rsi)
    movdqu 4093(%rsi),%xmm1
    movdqu %xmm1,8187(%rsi)
    cmp %rax,8187(%rsi)
    jne 3f
#endif
    xor %eax,%eax
    ret
3:
    mov $9,%eax
    ret
