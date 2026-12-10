/* falconOS kernel entry.
 *
 * The UEFI loader enters here with the SysV ABI and FalconBootInfo* in RDI.
 * Switch off the firmware stack before doing anything that can fault.
 */

.section .bss
.align 16
stack_bottom:
    .skip 65536
stack_top:

.section .text
.global _start
.type _start, @function
_start:
    movabsq $stack_top, %rsp
    xorl %ebp, %ebp
    andq $-16, %rsp
    call kernel_main
1:
    cli
    hlt
    jmp 1b
.size _start, .-_start
