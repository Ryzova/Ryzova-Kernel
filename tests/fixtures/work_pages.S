/* SPDX-License-Identifier: GPL-3.0-only */
/* One unique tag per 4 KiB page. Check the same tags in reverse. */
#ifndef WORK_MIB
#define WORK_MIB 4096
#endif
#ifndef STRIDE
#define STRIDE 4096
#endif
.global _start
.text
_start:
    lea region(%rip), %rsi
    mov $(WORK_MIB * 1048576 / STRIDE), %ecx
    mov %ecx,%edx
1:
    mov %ecx,(%rsi)
#ifdef K11_SWAP
    mov %ecx,4092(%rsi)
#endif
    add $STRIDE,%rsi
    dec %ecx
    jnz 1b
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
    mov $1,%eax
    mov $1,%edi
    lea done(%rip),%rsi
    mov $(end-done),%edx
    syscall
    xor %edi,%edi
    jmp 4f
3:
    mov $1,%edi
4:
    mov $60,%eax
    syscall
done:
    .ascii "WORK_TAGS_OK\n"
end:
.bss
.balign 4096
region:
    .skip WORK_MIB * 1048576
