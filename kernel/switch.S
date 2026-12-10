.section .text

/* void resume_frame(U64 rsp)
 *
 * Restore a full InterruptFrame and return with iretq.  This is used both
 * for preemption from the timer ISR and for cooperative int 0x30 yields.
 */
.global resume_frame
.type resume_frame, @function
resume_frame:
    movq %rdi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rsi
    popq %rdi
    popq %rbp
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    addq $16, %rsp
    iretq
.size resume_frame, .-resume_frame
