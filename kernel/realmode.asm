; Calls the BIOS's disk services (INT 13h), which need real mode.
;
; Real mode has the first megabyte in pieces of 64 KiB. The first piece has
; room for all that is needed, so that every segment register can be 0:
;
;   0x00000   the BIOS's interrupt vectors and variables
;   0x00500   E820 map from the boot sector
;   0x07C00   boot sector; the stack for the BIOS grows down from here
;   0x07E00   a copy of low_start to low_end, made by bios_init
;   0x07F80   its variables, for bios.c as well
;   0x08000   what is transferred, 32 KiB
;   0x10000   kernel
;
; BIOSes differ in what they leave behind. This relies on no more than
; SS:SP, and sets everything else again.

LOW         equ 0x7E00
VARS        equ 0x7F80
STACK       equ 0x7C00

regs        equ VARS            ; struct bios_regs
old_gdt     equ VARS + 0x10
old_idt     equ VARS + 0x18
old_tr      equ VARS + 0x1E
old_esp     equ VARS + 0x20
old_cr0     equ VARS + 0x24
old_cr3     equ VARS + 0x28
old_cr4     equ VARS + 0x2C

; See gdt.c. The 16-bit segments have the limits that real mode needs.
KCODE       equ 0x08
KDATA       equ 0x10
CODE16      equ 0x30
DATA16      equ 0x38

%define low(label) (LOW + (label) - low_start)

section .text

; void bios_enter(void)
; Runs INT 13h with the registers in regs, and puts there what it returns.
; The caller has turned interrupts off and arranged PICs and PIT.
global bios_enter
[bits 32]
bios_enter:
    pushad
    pushfd
    sgdt [old_gdt]              ; the BIOS may load its own
    sidt [old_idt]
    str [old_tr]
    mov [old_esp], esp
    mov eax, cr4
    mov [old_cr4], eax
    mov eax, cr3
    mov [old_cr3], eax
    mov eax, cr0
    mov [old_cr0], eax

    and eax, 0x7FFFFFFF         ; paging off: this is at its own address
    mov cr0, eax
    xor eax, eax
    mov cr3, eax                ; and forget the pages
    jmp CODE16:low(low_start)

[bits 16]
low_start:
    mov ax, DATA16
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov eax, cr0
    and al, 0xFE
    mov cr0, eax
    jmp 0:low(.real)
.real:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, STACK
    lidt [low(real_idt)]

    ; Interrupts keep the numbers that idt.c gave them, 0x20 and up, which
    ; mean nothing to a BIOS: they are DOS's. Each goes on to where the
    ; BIOS has it. To renumber them would lose those that are waiting.
    mov di, 0x20 * 4
    mov eax, low(irqs)
    mov cx, 16
.vector:
    stosd
    add ax, irqs.second - irqs
    loop .vector

    ; Clear the high halves, too. A BIOS may use ESP or ESI for an address.
    movzx eax, word [regs]
    xor ebx, ebx
    xor ecx, ecx
    movzx edx, word [regs + 2]
    movzx esi, word [regs + 4]
    xor edi, edi
    xor ebp, ebp
    sti
    int 0x13
    cli                         ; from here to SETC the carry flag stays
    mov ds, [cs:low(zero)]
    mov [regs], ax
    setc [regs + 6]

    o32 lgdt [old_gdt]
    o32 lidt [old_idt]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp dword KCODE:back

irqs:
    jmp far [cs:0x08 * 4]
.second:
%assign i 0x09
%rep 7
    jmp far [cs:i * 4]
%assign i i + 1
%endrep
%assign i 0x70
%rep 8
    jmp far [cs:i * 4]
%assign i i + 1
%endrep

real_idt:
    dw 0x3FF
    dd 0
zero:
    dw 0
low_end:

%if low_end - low_start > VARS - LOW
%error the code for real mode is too long
%endif

[bits 32]
back:
    mov eax, KDATA
    mov ds, eax
    mov es, eax
    mov fs, eax
    mov gs, eax
    mov ss, eax

    ; Without the A20 line every other megabyte is missing, and this task's
    ; stack may be in one. Port 0x92 is what the boot sector uses, too.
    in al, 0x92
    test al, 2
    jnz .a20
    or al, 2
    and al, 0xFE                ; that bit is the reset button
    out 0x92, al
.a20:
    mov esp, [old_esp]
    mov eax, [old_cr4]
    mov cr4, eax
    mov eax, [old_cr3]
    mov cr3, eax
    mov eax, [old_cr0]
    mov cr0, eax
    jmp .paged
.paged:
    mov edx, [old_gdt + 2]
    movzx eax, word [old_tr]
    and byte [edx + eax + 5], 0xFD      ; LTR wants a TSS that isn't busy
    ltr ax
    popfd
    popad
    ret

section .rodata

global bios_low, bios_low_size
bios_low:       dd low_start
bios_low_size:  dd low_end - low_start
