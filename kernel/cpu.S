.section .text

/* void gdt_load(const GdtPointer* pointer, U16 code_selector,
 *               U16 data_selector)
 * RDI = pointer, ESI = code selector, EDX = data selector.
 */
.global gdt_load
.type gdt_load, @function
gdt_load:
    lgdt (%rdi)
    movw %dx, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    movzwl %si, %esi
    pushq %rsi
    leaq 1f(%rip), %rax
    pushq %rax
    lretq
1:
    ret
.size gdt_load, .-gdt_load

/* void tss_load(U16 selector) */
.global tss_load
.type tss_load, @function
tss_load:
    movzwl %di, %eax
    ltr %ax
    ret
.size tss_load, .-tss_load

/* void idt_load(const IdtPointer* pointer) */
.global idt_load
.type idt_load, @function
idt_load:
    lidt (%rdi)
    ret
.size idt_load, .-idt_load

/* void write_cr3(U64 value) */
.global write_cr3
.type write_cr3, @function
write_cr3:
    movq %rdi, %cr3
    ret
.size write_cr3, .-write_cr3

/* U64 read_cr3() */
.global read_cr3
.type read_cr3, @function
read_cr3:
    movq %cr3, %rax
    ret
.size read_cr3, .-read_cr3

/* U64 read_cr2() */
.global read_cr2
.type read_cr2, @function
read_cr2:
    movq %cr2, %rax
    ret
.size read_cr2, .-read_cr2

/* void cpu_wait_interrupt(): enable interrupts and halt once. */
.global cpu_wait_interrupt
.type cpu_wait_interrupt, @function
cpu_wait_interrupt:
    sti
    hlt
    ret
.size cpu_wait_interrupt, .-cpu_wait_interrupt
