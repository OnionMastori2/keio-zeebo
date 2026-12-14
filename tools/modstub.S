@ Keio Zeebo port - BREW .mod startup stub (original implementation).
@ Header words (filled by elf2mod.py), offsets from the start of the file:
@   +4  relocation table start   (image offset)
@   +8  relocation table end     (image offset; the table lives at the start of BSS)
@   +12 image size including BSS
@   +16 entry point (AEEMod_Load) (image offset)
@ The image follows this 0x9C-byte stub and is linked at address 0.
        .syntax unified
        .arm
        .text
        .global _start
_start:
        b       start
hdr_rel:    .word 0
hdr_relend: .word 0
hdr_total:  .word 0
hdr_entry:  .word 0
start:
        push    {r4-r8}
        adr     r8, _start              @ r8 = load address of the stub
        add     r7, r8, #0x9c           @ r7 = image base
        @ the loader keeps two words in front of the module; keep them in front of the image too
        ldr     r4, [r8, #-8]
        str     r4, [r7, #-8]
        ldr     r4, [r8, #-4]
        str     r4, [r7, #-4]
        @ apply relocations: each entry is the image offset of a word that needs the base added
        ldr     r4, hdr_rel
        ldr     r5, hdr_relend
        add     r4, r4, r7
        add     r5, r5, r7
1:      cmp     r4, r5
        bhs     2f
        ldr     r6, [r4], #4
        ldr     r3, [r7, r6]
        add     r3, r3, r7
        str     r3, [r7, r6]
        b       1b
        @ clear the table (it sits in BSS), never past the end of the image
2:      ldr     r4, hdr_rel
        ldr     r5, hdr_relend
        ldr     r6, hdr_total
        cmp     r5, r6
        movhi   r5, r6
        add     r4, r4, r7
        add     r5, r5, r7
        mov     r6, #0
3:      cmp     r4, r5
        strlo   r6, [r4], #4
        blo     3b
        ldr     r3, hdr_entry
        add     r3, r3, r7
        pop     {r4-r8}
        bx      r3
        .balign 4
        .space  0x9c - (. - _start)
