/* SPDX-License-Identifier: GPL-3.0-only */
/* Keep the low bit of 2^60 + 1 across a ten-byte spill spanning two pages.
 * Rounding through binary64 loses it. Verify a multi-step FPREM as well. */
.global _start
.text
_start:
    fninit
    fildq big
    fld1
    faddp
    fstpt spill
    fldt spill
    fildq big
    fsubrp
    fistpq spill
    cmpq $1,spill
    jne fail

    fildl three
    fldt power
    mov $8,%ecx
again:
    fprem
    fnstsw %ax
    test $0x400,%eax
    jz check
    dec %ecx
    jne again
    jmp fail
check:
    fistpl spill
    fstp %st(0)
    cmpl $2,spill
    jne fail

    movsd nine,%xmm1
    sqrtsd %xmm1,%xmm0
    cvttsd2siq %xmm0,%r10
    cmp $3,%r10
    jne fail
    mov $1,%eax
    mov $1,%edi
    mov $msg,%esi
    mov $len,%edx
    syscall
    cmp $len,%eax
    jne fail
    xor %edi,%edi
    jmp done
fail:
    mov $1,%edi
done:
    mov $60,%eax
    syscall
.section .rodata
big: .quad 0x1000000000000000
three: .long 3
power: .quad 0x8000000000000000
       .word 0x4080 /* 2^129 */
nine: .double 9.0
msg: .ascii "TOS1-L3 FP OK\n"
.set len,.-msg
.bss
.balign 4096
.skip 4091
spill: .skip 10
.section .note.GNU-stack,"",@progbits
