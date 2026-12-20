/* Cooperative ARM/VFP context switch; same OS thread, AAPCS hard-float. */
.syntax unified
.arm
.fpu vfp
.text
.align 2
.global hle_plat_ctx_swap
.type hle_plat_ctx_swap, %function
hle_plat_ctx_swap:
    stmia r0!, {r4-r11, sp, lr}
    vstmia r0!, {d8-d15}
    vmrs r2, fpscr
    str r2, [r0]
    add r2, r1, #40
    vldmia r2!, {d8-d15}
    ldr r3, [r2]
    vmsr fpscr, r3
    ldmia r1, {r4-r11, sp, lr}
    bx lr
.size hle_plat_ctx_swap, .-hle_plat_ctx_swap
.section .note.GNU-stack,"",%progbits
