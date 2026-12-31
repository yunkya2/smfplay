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
        .text
        .even
        .globl trace_entry
trace_entry:
        lea     stack_top(%pc),%sp
        /* crt0 clears up to A1 and adds both sizes to it for SETBLOCK. */
        lea     stack_base(%pc),%a1
        bra.w   _start
