/* SPDX-License-Identifier: GPL-3.0-only */
/* Run with a fresh 24x80 controlling terminal on Linux and Compact Linux. */
.text
.global _start
.macro check value=0
    cmp $\value,%rax
    jne fail
.endm
.macro ioctl operation, address, result=0
    mov $16,%eax
    mov %r12d,%edi
    mov $\operation,%esi
    mov $\address,%rdx
    syscall
    check \result
.endm
.macro pending value
    mov $127,%eax
    mov $signals,%edi
    mov $8,%esi
    syscall
    check
    mov signals,%rax
    and $0x8000000,%eax
    check \value
.endm
_start:
    mov $2,%eax
    mov $tty,%edi
    mov $2,%esi
    syscall
    test %rax,%rax
    js fail
    mov %eax,%r12d
    ioctl 0x5401,termios
    testl $2,termios+12
    jz fail
    ioctl 0x5402,termios
    ioctl 0x5401,-1,-14
    ioctl 0x5402,-1,-14
    ioctl 0x540f,group
    mov $111,%eax
    syscall
    cmp group,%eax
    jne fail
    ioctl 0x5410,group
    ioctl 0x5410,badgroup,-3
    ioctl 0x5410,-1,-14
    ioctl 0x540f,other
    mov group,%eax
    cmp other,%eax
    jne fail
    ioctl 0x5429,other
    mov $124,%eax
    xor %edi,%edi
    syscall
    cmp other,%eax
    jne fail
    ioctl 0x5413,size
    cmpl $0x00500018,size
    jne fail
    mov $14,%eax
    xor %edi,%edi
    mov $mask,%esi
    xor %edx,%edx
    mov $8,%r10d
    syscall
    check
    ioctl 0x5414,size
    pending 0
    ioctl 0x5414,newsize
    pending 0x8000000
    ioctl 0x5413,size
    cmpl $0x0069002a,size
    jne fail
    mov $57,%eax
    syscall
    test %eax,%eax
    js fail
    jz child
    mov %eax,%edi
    mov $other,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    mov $61,%eax
    syscall
    test %eax,%eax
    jle fail
    cmpl $0,other
    jne fail
    mov $1,%eax
    mov $1,%edi
    mov $message,%esi
    mov $length,%edx
    syscall
    check length
success:
    xor %edi,%edi
    jmp done
child:
    mov $112,%eax
    syscall
    test %eax,%eax
    jle fail
    xor %r12d,%r12d
    ioctl 0x540f,other,-25
    mov $2,%eax
    mov $tty,%edi
    mov $2,%esi
    syscall
    check -6
    jmp success
fail:
    mov $1,%edi
done:
    mov $60,%eax
    syscall
.section .rodata
tty: .asciz "/dev/tty"
message: .ascii "TOS1-L5 TTY OK\n"
.set length,.-message
badgroup: .long 0x70000000
mask: .quad 0x8000000
newsize: .long 0x0069002a,0
.data
group: .long 0
other: .long 0
size: .quad 0
signals: .quad 0
.balign 4096
.skip 4080
termios: .zero 36
.section .note.GNU-stack,"",@progbits
