/* elf2x68k collects .stack after COMMON at the end of .bss.
   Keep crt0's size variables and the loader reservation in sync. */
        .equ stack_bytes,5120
        .equ heap_bytes,1024
        .data
        .balign 4
        .globl _stack_size,_heap_size
_stack_size: .long stack_bytes
_heap_size:  .long heap_bytes

        .section .stack,"aw",@nobits
        .balign 4
stack_base:
        .space stack_bytes
stack_top:
        .space heap_bytes
reserve_end:
        .text
        .even
        .globl trace_entry
trace_entry:
        lea     stack_top(%pc),%sp
#ifdef ITOR_TRACE
        movem.l %d0-%d7/%a0-%a6,-(%sp)
        lea     mcb_hex(%pc),%a2
        move.l  %a0,%d0
        bsr.w   hex32
        lea     end_hex(%pc),%a2
        move.l  8(%a0),%d0
        bsr.w   hex32
        lea     a1_hex(%pc),%a2
        move.l  %a1,%d0
        bsr.w   hex32
        lea     need_hex(%pc),%a2
        lea     reserve_end(%pc),%a3
        move.l  %a3,%d0
        bsr.w   hex32
        pea     marker(%pc)
        .word   0xff09          /* PRINT */
        addq.l  #4,%sp
        move.w  #1,-(%sp)
        pea     path(%pc)
        .word   0xff3d          /* OPEN for writing */
        tst.l   %d0
        bpl.s   opened
        clr.w   4(%sp)
        .word   0xff8b          /* NEWFILE, never truncate */
opened:
        addq.l  #6,%sp
        tst.l   %d0
        bmi.s   failed
        move.w  %d0,%d3
        move.w  #2,-(%sp)
        clr.l   -(%sp)
        move.w  %d3,-(%sp)
        .word   0xff42          /* SEEK to end */
        addq.l  #8,%sp
        tst.l   %d0
        bmi.s   close_file
        move.l  #line_end-line,-(%sp)
        pea     line(%pc)
        move.w  %d3,-(%sp)
        .word   0xff40          /* WRITE */
        lea     10(%sp),%sp
close_file:
        move.l  %d0,%d4
        move.w  %d3,-(%sp)
        .word   0xff3e          /* CLOSE */
        addq.l  #2,%sp
        tst.l   %d0
        bmi.s   failed
        cmpi.l  #line_end-line,%d4
        beq.s   resume
failed:
        pea     error(%pc)
        .word   0xff09
        addq.l  #4,%sp
resume:
        movem.l (%sp)+,%d0-%d7/%a0-%a6
#endif
        /* crt0 clears up to A1 and adds both sizes to it for SETBLOCK. */
        lea     stack_base(%pc),%a1
        bra.w   _start
#ifdef ITOR_TRACE
hex32:
        moveq   #7,%d1
1:      rol.l   #4,%d0
        moveq   #15,%d2
        and.b   %d0,%d2
        cmpi.b  #10,%d2
        bcs.s   2f
        addq.b  #7,%d2
2:      addi.b  #48,%d2
        move.b  %d2,(%a2)+
        dbra    %d1,1b
        rts
marker: .asciz  "[ITOR:E]"
error:  .asciz  "[ENT!]"
path:   .asciz  "ITOR.ENT"
line:   .ascii  "stage=entry mcb="
mcb_hex:  .space 8
          .ascii " end="
end_hex:  .space 8
          .ascii " a1="
a1_hex:   .space 8
          .ascii " need="
need_hex: .space 8
          .ascii "\r\n"
line_end:
        .even
#endif
