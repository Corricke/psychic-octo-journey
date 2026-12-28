; OctoOS boot sector
;
; Loaded by the BIOS at 0000:7C00. Loads the kernel from disk to 0x10000
; using INT 13h extensions, marks the disk so that the kernel can recognize
; it, collects the E820 memory map for the kernel, enables the A20 line, and
; jumps to 32-bit protected mode.

[org 0x7C00]
[bits 16]

KERNEL_LBA     equ 1            ; kernel starts in the sector after us
KERNEL_CHUNKS  equ KERNEL_SECTORS / 64  ; set by the Makefile
%if KERNEL_SECTORS % 64
%error KERNEL_SECTORS must be a multiple of 64
%elif KERNEL_SECTORS > 896
%error the kernel would be loaded over the stack at 0x90000
%endif
TRIES          equ 5            ; for each read
KERNEL_SEG     equ 0x1000       ; physical 0x10000
KERNEL_MAGIC   equ 'Octo'       ; at offset 4: see kernel/entry.asm
E820_COUNT     equ 0x0500       ; u32 entry count
E820_MAP       equ 0x0504       ; 24-byte entries follow

; Known to kernel/disk.c, which compares MARK_SIZE bytes from the start.
MARK_LBA       equ 2047         ; the last sector before the filesystem
MARK_SIZE      equ 424
mark           equ $$ + 4       ; a number that is different at every boot
boot_drive     equ $$ + 8

start:
    jmp short code
    nop
    ; On a USB stick, some BIOSes take what follows for the description of a
    ; FAT filesystem and correct it before they start this. So nothing can
    ; be here but variables.
    times 0x5A - ($ - $$) db 0

code:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [boot_drive], dl

    ; Load the kernel with extended reads, 64 sectors (32 KiB) per call
    ; so each lands exactly inside one real-mode segment.
    mov cx, KERNEL_CHUNKS
    mov bp, 64
.load:
    mov ax, 0x4200              ; read
    call disk
    jc disk_error
    add word [dap + 8], 64      ; next LBA
    add word [dap + 6], 0x800   ; next segment (32 KiB / 16)
    loop .load

    ; It is something else if the sectors of this disk have another size,
    ; or if the BIOS told us the number of another disk.
    mov ax, KERNEL_SEG
    mov es, ax
    cmp dword [es:4], KERNEL_MAGIC
    jne disk_error
    push ds
    pop es

    ; The kernel would rather use the disk without the BIOS. It must not
    ; take another one for it, not even an exact copy. So write this sector
    ; as it is now to a place that is free, with a number that no other disk
    ; has there: from the CPU's clock and the time of day. If that fails,
    ; the kernel goes on using the BIOS.
    rdtsc
    add eax, [0x046C]
    mov [mark], eax
    mov bp, 1
    mov word [dap + 6], 0x7C00 / 16
    mov word [dap + 8], MARK_LBA
    mov ax, 0x4300              ; write
    call disk

    call do_e820

    ; Enable A20 via the fast gate.
    in al, 0x92
    or al, 2
    out 0x92, al

    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp 0x08:pm_start

; Do what AX says with BP sectors. USB sticks in particular may fail now and
; then: reset the drive and try again. Sets the carry flag if that didn't
; help.
disk:
    mov di, TRIES
.try:
    mov [dap + 2], bp           ; a failure changes the count
    pusha
    mov si, dap
    mov dl, [boot_drive]
    int 0x13
    popa                        ; leaves the carry flag alone
    jnc .done
    pusha
    mov ah, 0                   ; reset
    mov dl, [boot_drive]
    int 0x13
    popa
    dec di
    jnz .try
    stc
.done:
    ret

disk_error:
    mov si, msg_err
.print:
    lodsb
    test al, al
    jz .halt
    mov ah, 0x0E
    int 0x10
    jmp .print
.halt:
    hlt
    jmp .halt

; Query the BIOS E820 memory map into E820_MAP, count into E820_COUNT.
do_e820:
    xor ebx, ebx
    xor bp, bp                  ; entry counter
    mov di, E820_MAP
.loop:
    mov eax, 0xE820
    mov edx, 0x534D4150         ; 'SMAP'
    mov ecx, 24
    mov dword [es:di + 20], 1   ; ACPI 3.x: assume entry is valid
    int 0x15
    jc .done
    cmp eax, 0x534D4150
    jne .done
    inc bp
    add di, 24
    test ebx, ebx
    jnz .loop
.done:
    movzx eax, bp
    mov [E820_COUNT], eax
    ret

[bits 32]
pm_start:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000
    jmp 0x08:0x10000

[bits 16]
; Marked as accessed, which the CPU would do otherwise: this sector must stay
; as it was written to MARK_LBA.
gdt:
    dq 0                        ; null descriptor
    dq 0x00CF9B000000FFFF       ; 0x08: flat 4 GiB code
    dq 0x00CF93000000FFFF       ; 0x10: flat 4 GiB data
gdt_desc:
    dw gdt_desc - gdt - 1
    dd gdt

msg_err:    db "OctoOS: disk read error", 13, 10, 0

times MARK_SIZE - ($ - $$) db 0
dap:                            ; disk address packet for INT 13h AH=42h
    db 16, 0
    dw 0                        ; sectors: see `disk`
    dw 0x0000, KERNEL_SEG       ; address offset:segment
    dq KERNEL_LBA

; Bytes 440 to 445 are for Windows, which numbers the disks that it sees.

; MBR partition table: one FAT16 partition for the filesystem. Everything
; modern (and our kernel) uses the LBA. The CHS fields are for BIOSes that
; look there for the geometry, and as usual assume 255 heads, 63 sectors.
times 446 - ($ - $$) db 0
    db 0x80                     ; bootable
    db 32, 33, 0                ; CHS start: head, sector, cylinder
    db 0x06                     ; type: FAT16
    db 10, 8, 2                 ; CHS end
    dd 2048                     ; start LBA (1 MiB); the kernel is below
    dd 30720                    ; sector count (15 MiB)
times 510 - ($ - $$) db 0
dw 0xAA55
