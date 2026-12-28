; A BIOS as odd as real ones can be, which QEMU's isn't. This boot sector
; puts itself between INT 13h and OctoOS, and then starts OctoOS's own boot
; sector, which the test has moved to sector 2046. The second half of this
; is in sector 2045.
;
; Whenever the kernel calls, it checks that all is as a BIOS needs it, and
; stops with a letter on the serial port if not. It also does what the test
; has asked for in `odd`.

[org 0]
[bits 16]

TICKS       equ 0x01            ; wait for the BIOS's clock to go on
DEAF        equ 0x02            ; have interrupts off for 3 of its ticks
FAIL        equ 0x04            ; every 4th call fails, and does nothing
MESS        equ 0x08            ; change every register that a BIOS might
BIG         equ 0x10            ; say that sectors have 4096 bytes
NO_INFO     equ 0x20            ; not know AH=48h
GREEDY      equ 0x40            ; keep 100 KB of memory for itself
RENUMBER    equ 0x80            ; after 3 writes, drive 80h is the next one

KERNEL      equ 0x7E00          ; the boot sector calls from below this

    jmp short start
    nop
odd: db 0

start:
    cli
    cld
    xor ax, ax
    mov ds, ax
    mov ss, ax
    mov sp, 0x7C00
    test byte [0x7C00 + odd], GREEDY
    jz .modest
    sub word [0x413], 100
.modest:
    dec word [0x413]            ; take the last KB of memory
    mov ax, [0x413]
    shl ax, 6
    mov es, ax
    xor di, di
    mov si, sp
    mov cx, 256
    rep movsw
    push es
    push word .moved
    retf
.moved:
    push cs
    pop ds
    mov [packet + 6], cs
    mov si, packet
    mov ah, 0x42
    int 0x13                    ; the rest of this
    mov dword [packet + 4], 0x7C00
    inc word [packet + 8]
    mov ah, 0x42
    int 0x13                    ; OctoOS's boot sector, over this one

    mov es, cx                  ; 0
    mov eax, [es:0x13 * 4]
    mov [old], eax
    mov word [es:0x13 * 4], hook
    mov [es:0x13 * 4 + 2], cs
    in al, 0x21
    mov [masks], al
    in al, 0xA1
    mov [masks + 1], al
    call sum
    mov [vectors], eax
    push cx
    pop ds
    sti
    jmp 0:0x7C00

packet:
    db 16, 0
    dw 1
    dw rest, 0
    dq 2045

times 440 - ($ - $$) db 0
times 512 - ($ - $$) db 0       ; the test puts the partition table here
rest:

; Add up the interrupt vectors, but for those that aren't the BIOS's.
sum:
    xor eax, eax
    xor si, si
.next:
    rol eax, 1
    add eax, [es:si]
    add si, 4
    cmp si, 0x20 * 4
    jne .more
    mov si, 0x40 * 4
.more:
    cmp si, 0x78 * 4
    jb .next
    ret

count:                          ; of channel 0 of the PIT
    mov al, 0
    out 0x43, al
    in al, 0x40
    mov ah, al
    in al, 0x40
    xchg al, ah
    ret

hook:
    push bp
    mov bp, sp
    cmp word [bp + 2], KERNEL
    pop bp
    jae .kernel
    jmp far [cs:old]
.kernel:
    push bp
    mov bp, sp
    pushad
    push ds
    push es
    push cs
    pop ds
    push 0
    pop es

    mov dl, 'H'                 ; high halves of the registers
    or eax, esp
    or eax, ebx
    or eax, ecx
    or eax, edx
    or eax, esi
    or eax, edi
    or eax, ebp
    shr eax, 16
    jnz .wrong
    mov dl, 'V'                 ; vectors
    call sum
    cmp eax, [vectors]
    jne .wrong
    mov dl, 'I'                 ; interrupts are on
    test byte [bp + 7], 0x02
    jz .wrong
    mov dl, 'M'                 ; masks; the keyboard and COM1 may be off
    in al, 0x21
    xor al, [masks]
    test al, ~0x12
    jnz .wrong
    in al, 0xA1
    cmp al, [masks + 1]
    jne .wrong

    test byte [odd], TICKS
    jz .heard
    mov dl, 'T'
    sti
    xor cx, cx
    mov bx, [es:0x46C]
    add bx, 2
.wait:
    call count
    cmp ax, cx
    jb .lower
    mov cx, ax                  ; the highest that it counts from
.lower:
    mov ax, [es:0x46C]
    sub ax, bx
    js .wait
    cmp cx, 0x3000              ; the kernel has it start from 11931
    jae .slow
    cmp ax, 100                 ; a busy computer can miss the high ones
    jb .wait
    jmp .wrong
.slow:
    cli
.heard:
    test byte [odd], DEAF
    jz .awake
    mov cx, 3
.deaf:
    mov bx, ax
    call count
    cmp ax, bx
    jbe .deaf                   ; it goes down until it starts again
    loop .deaf
.awake:
    mov al, [odd]
    test al, FAIL
    jz .do
    inc byte [calls]
    test byte [calls], 3
    jz .fail
.do:
    test al, NO_INFO
    jz .known
    cmp byte [bp - 3], 0x48     ; AH of the caller
    je .fail
.known:
    test al, RENUMBER
    jz .same
    cmp byte [writes], 3
    jne .number
    inc byte [bp - 12]          ; DL of the caller
    jmp .same
.number:
    cmp byte [bp - 3], 0x43
    jne .same
    inc byte [writes]
.same:
    pop es
    pop ds
    popad
    pop bp
    pushf
    call far [cs:old]
    mov [cs:result], ax
    setc [cs:failed]
    cmp si, 0x8000              ; only AH=48h has its buffer there
    jne .return
    test byte [cs:odd], BIG
    jz .return
    mov word [si + 24], 4096
    jmp .return
.fail:
    pop es
    pop ds
    popad
    pop bp
    mov word [cs:result], 0x8000
    mov byte [cs:failed], 1
.return:
    test byte [cs:odd], MESS
    jz .clean
    in al, 0x92
    and al, 0xFC                ; no A20 line
    out 0x92, al
    fninit
    fldcw [cs:zero]             ; all errors on
    fldz
    fld1
    fdiv st1                    ; and there is one
    o32 lgdt [cs:zero]
    mov eax, 0xDEADBEEF
    mov ebx, eax
    mov ecx, eax
    mov edx, eax
    mov esi, eax
    mov edi, eax
    mov ebp, eax
    mov cr3, eax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    std
.clean:
    sti
    mov ax, [cs:result]
    bt word [cs:failed], 0
    retf 2

.wrong:
    mov al, dl
    mov dx, 0x3F8
    out dx, al
    cli
    hlt

zero:       times 6 db 0

old:        dd 0
vectors:    dd 0
masks:      dw 0
result:     dw 0
failed:     dw 0
calls:      db 0
writes:     db 0

times 1024 - ($ - $$) db 0
