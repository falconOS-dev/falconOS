/* AP bring-up trampoline.
 *
 * Copied to physical 0x8000 and started with SIPI vector 0x08.  It runs in
 * 16-bit real mode, enters 32-bit protected mode, turns on PAE + long mode
 * with the BSP's page tables, then enters 64-bit mode and calls ap_main().
 *
 * The blob is position-independent except for the deliberately fixed
 * absolute addresses 0x8000..0x8Fxx, which are valid both before and after
 * paging is enabled because the kernel identity-maps the low 1 MiB.
 */

.section .trampoline, "ax"
.global ap_trampoline_start
.global ap_trampoline_end

ap_trampoline_start:
.code16
    cli
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x7000, %sp
    lgdtl 0x8F00

    movl %cr0, %eax
    orl $0x00000001, %eax
    movl %eax, %cr0
    ljmpl $0x18, $0x8100

    .org 0x0100
.code32
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    movl $0x7000, %esp

    movl 0x8F10, %eax
    movl %eax, %cr3

    movl %cr4, %eax
    orl $0x00000020, %eax          /* CR4.PAE */
    movl %eax, %cr4

    movl $0xC0000080, %ecx         /* IA32_EFER */
    rdmsr
    orl $0x00000100, %eax          /* EFER.LME */
    wrmsr

    movl %cr0, %eax
    orl $0x80000000, %eax          /* CR0.PG */
    movl %eax, %cr0
    ljmpl $0x08, $0x8200

    .org 0x0200
.code64
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss

    /* Enable the xAPIC on this CPU before touching its registers: a disabled
     * LAPIC may not respond to MMIO reads of the ID register. */
    movl $0x1B, %ecx               /* IA32_APIC_BASE */
    rdmsr
    andl $0xFFF, %eax              /* drop the old base, keep low flags */
    movq 0x8F18, %r8
    andl $0xFFFFF000, %r8d
    orl %r8d, %eax
    orl $(1 << 11), %eax           /* APIC global enable */
    andl $0xFFFFFBFF, %eax         /* xAPIC, not x2APIC */
    xorl %edx, %edx
    wrmsr

    movq 0x8F18, %rcx              /* local APIC base */
    movl 0x20(%rcx), %eax          /* APIC ID */
    shrl $24, %eax
    movl %eax, %edi                /* argument: APIC ID */

    /* `movl %eax,%edi` zero-extends RDI.  Use the full (not truncated)
     * APIC id for both ap_main() and a collision-free temporary stack.
     * APIC IDs are hardware ids, not dense 0..kMaxCpus-1 indices. */
    movq %rdi, %rcx
    shlq $14, %rcx                 /* 16 KiB per CPU + 16 KiB */
    addq $0x10000, %rcx
    addq $16384, %rcx
    movq %rcx, %rsp
    andq $-16, %rsp

    movabsq $ap_main, %rax
    callq *%rax

1:
    cli
    hlt
    jmp 1b

    .org 0x0E00
    .quad 0x0000000000000000       /* null */
    .quad 0x00AF9A000000FFFF       /* 64-bit code, selector 0x08 */
    .quad 0x00CF92000000FFFF       /* data, selector 0x10 */
    .quad 0x00CF9A000000FFFF       /* 32-bit code, selector 0x18 */

    .org 0x0F00
    .short 0x001F                  /* GDT limit */
    .long 0x8E00                   /* GDT base */

    .org 0x0F10
    .quad 0x0000000000000000       /* PML4 physical, patched */
    .quad 0x0000000000000000       /* LAPIC base, patched */

ap_trampoline_end:
