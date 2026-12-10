/* falconOS userland CRT0.  Kernel enters _start with an empty user stack;
 * DS/ES are loaded with the ring-3 data selector.  We align the stack,
 * call main(), then exit(). */

.section .text
.global _start
.type _start, @function
_start:
    movw $0x23, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs

    xorq %rbp, %rbp
    /* Align RSP to 16 before call; call pushes 8, so inside main RSP%16==8. */
    andq $-16, %rsp
    xorl %edi, %edi   /* argc = 0 */
    xorl %esi, %esi   /* argv = NULL */
    call main
    movl %eax, %edi
    call exit
1:  jmp 1b
.size _start, .-_start

/* int main(void); */
