; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Protected-mode exerciser for the 486 core (DOS .COM).
; Tests: PM entry, paging + #PF restart, #GP with error code, ring 3 via IRET,
; INT 80h from ring 3 (TSS stack switch), call gate, CLI #GP at CPL3,
; V86 mode with a monitor reflecting INT, hardware task switch, back to real mode.
org 100h
bits 16

start:
    mov [rm_cs], cs
    mov [rm_sp], sp
    xor eax, eax
    mov ax, cs
    shl eax, 4
    mov [base], eax
    ; patch descriptor bases
    mov di, gdt + 0x08
    call setbase
    mov di, gdt + 0x10
    call setbase
    mov di, gdt + 0x20
    call setbase
    mov di, gdt + 0x28
    call setbase
    mov di, gdt + 0x38
    call setbase
    mov di, gdt + 0x40
    call setbase
    ; TSS descriptors
    mov eax, [base]
    add eax, tss1
    mov di, gdt + 0x30
    call setbase_eax
    mov eax, [base]
    add eax, tss2
    mov di, gdt + 0x50
    call setbase_eax
    ; GDTR / IDTR
    mov eax, [base]
    add eax, gdt
    mov [gdtr + 2], eax
    mov eax, [base]
    add eax, idt
    mov [idtr + 2], eax
    ; IDT entries (32-bit interrupt gates, selector 08)
    mov ax, gp_handler
    mov bx, 13
    mov cl, 0x8E
    call setgate
    mov ax, pf_handler
    mov bx, 14
    mov cl, 0x8E
    call setgate
    mov ax, int80_handler
    mov bx, 0x80
    mov cl, 0xEE           ; DPL 3 interrupt gate
    call setgate
    ; page tables at a 4K-aligned spot inside our segment
    mov eax, [base]
    add eax, pagearea
    add eax, 0xFFF
    and eax, 0xFFFFF000
    mov [pd_lin], eax
    ; call gate target offset
    mov ax, gate_target
    mov [gdt + 0x48], ax
    cli
    lgdt [gdtr]
    lidt [idtr]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:pm32

setbase:
    mov eax, [base]
setbase_eax:
    mov [di + 2], ax
    shr eax, 16
    mov [di + 4], al
    mov [di + 7], ah
    ret

setgate:                   ; ax = offset, bx = vector, cl = type
    push bx
    shl bx, 3
    add bx, idt
    mov [bx], ax
    mov word [bx + 2], 0x08
    mov byte [bx + 4], 0
    mov [bx + 5], cl
    mov word [bx + 6], 0
    pop bx
    ret

bits 32
pm32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, stack_top
    mov ax, 0x18
    mov fs, ax
    mov byte [res + 0], 'P'

    ; ---- T2: paging. PD at pd_lin, PT right after: identity map 0-4MB.
    mov edi, [pd_lin]
    sub edi, [base]            ; offset in our segment
    mov ebx, edi
    ; clear PD and PT (8K)
    push edi
    mov ecx, 2048
    xor eax, eax
    rep stosd
    pop edi
    mov eax, [pd_lin]
    add eax, 0x1000
    or eax, 7
    mov [ebx], eax             ; PDE 0 -> PT, user, rw
    lea edi, [ebx + 0x1000]
    mov eax, 7
    mov ecx, 1024
.pt:
    stosd
    add eax, 0x1000
    loop .pt
    ; unmap linear page 0x300000 (PTE 0x300)
    mov dword [ebx + 0x1000 + 0x300 * 4], 0
    mov eax, [pd_lin]
    mov cr3, eax
    mov eax, cr0
    or eax, 0x80000000
    mov cr0, eax
    jmp .flush
.flush:
    ; write through the identity map and read back
    mov dword [fs:0x200000], 0x12345678
    cmp dword [fs:0x200000], 0x12345678
    jne .t2fail
    ; touch the unmapped page: the #PF handler maps it and the store restarts
    mov dword [pf_count], 0
    mov dword [fs:0x300010], 0xCAFEBABE
    cmp dword [pf_count], 1
    jne .t2fail
    cmp dword [fs:0x300010], 0xCAFEBABE
    jne .t2fail
    cmp dword [pf_cr2], 0x300010
    jne .t2fail
    mov byte [res + 1], 'P'
    jmp .t3
.t2fail:
    mov byte [res + 1], 'F'

    ; ---- T3: #GP with an error code (bad selector into DS)
.t3:
    mov dword [gp_count], 0
    mov dword [gp_resume], .t3after
    mov ax, 0x1238             ; beyond the GDT limit
    mov ds, ax
.t3after:
    mov ax, 0x10
    mov ds, ax
    cmp dword [gp_count], 1
    jne .t3fail
    cmp dword [gp_err], 0x1238
    jne .t3fail
    mov byte [res + 2], 'P'
    jmp .t4
.t3fail:
    mov byte [res + 2], 'F'

    ; ---- T4: ring 3 via IRET, INT 80h, call gate, CLI -> #GP
.t4:
    mov [tss1 + 4], esp        ; ring 0 stack for interrupts from ring 3
    mov word [tss1 + 8], 0x10
    mov ax, 0x30
    ltr ax
    mov dword [gp_resume], back_from_r3
    mov [r0_esp], esp
    push dword 0x43            ; ss = 0x40 | 3
    push dword r3_stack_top
    pushfd
    push dword 0x3B            ; cs = 0x38 | 3
    push dword ring3
    iretd
back_from_r3:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov esp, [r0_esp]
    cmp byte [r3_int_cpl], 0
    jne .t4fail
    cmp dword [r3_int_val], 0xA5A5
    jne .t4fail
    cmp byte [gate_cpl], 0
    jne .t4fail
    cmp dword [gp_count], 2
    jne .t4fail
    mov byte [res + 3], 'P'
    jmp .t5
.t4fail:
    mov byte [res + 3], 'F'

    ; ---- T5: V86 mode: run real-mode code that does INT 21h; the monitor reflects it.
.t5:
    mov dword [gp_resume], 0
    mov [r0_esp], esp
    mov dword [v86_int], 0
    xor eax, eax
    mov ax, [rm_cs]
    push eax                   ; gs
    push eax                   ; fs
    push eax                   ; ds
    push eax                   ; es
    push eax                   ; ss
    push dword v86_stack_top
    push dword 0x00020002      ; eflags: VM, IOPL 0
    push eax                   ; cs
    push dword v86code
    iretd
v86_done:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, [r0_esp]
    mov ax, 0x18
    mov fs, ax
    cmp dword [v86_int], 0x21
    jne .t5fail
    cmp word [v86_ax], 0x4321
    jne .t5fail
    mov byte [res + 4], 'P'
    jmp .t6
.t5fail:
    mov byte [res + 4], 'F'

    ; ---- T6: hardware task switch to task 2 and back
.t6:
    mov eax, cr3
    mov [tss2 + 0x1C], eax
    mov [tss1 + 0x1C], eax
    mov dword [tss2 + 0x20], task2
    mov dword [tss2 + 0x24], 0x2
    mov dword [tss2 + 0x38], task2_stack_top
    mov word [tss2 + 0x48], 0x10
    mov word [tss2 + 0x4C], 0x08
    mov word [tss2 + 0x50], 0x10
    mov word [tss2 + 0x54], 0x10
    mov word [tss2 + 0x58], 0x18
    mov word [tss2 + 0x5C], 0x10
    mov ebx, 0x11223344
    jmp 0x50:0
    ; task 2 jumps back here (the saved EIP of task 1)
    cmp byte [task2_ran], 1
    jne .t6fail
    cmp ebx, 0x11223344
    jne .t6fail
    str ax
    cmp ax, 0x30
    jne .t6fail
    mov byte [res + 5], 'P'
    jmp leave_pm
.t6fail:
    mov byte [res + 5], 'F'

leave_pm:
    ; paging off, back to 16-bit code, then real mode
    mov eax, cr0
    and eax, 0x7FFFFFFF
    mov cr0, eax
    jmp 0x20:pm16

task2:
    mov byte [task2_ran], 1
    mov ebx, 0xDEAD
    jmp 0x30:0

ring3:
    ; CPL 3 here
    mov ax, 0x43
    mov ds, ax
    mov eax, 0xA5A5
    int 0x80
    call 0x4B:0                ; through the call gate
    cli                        ; IOPL 0: #GP, which ends the ring 3 test
    jmp $

int80_handler:
    push ds
    push eax
    mov ax, 0x10
    mov ds, ax
    mov ax, cs
    and al, 3
    mov [r3_int_cpl], al
    pop eax
    mov [r3_int_val], eax
    pop ds
    iretd

gate_target:
    push ds
    mov ax, 0x10
    mov ds, ax
    mov ax, cs
    and al, 3
    mov [gate_cpl], al
    pop ds
    retf

gp_handler:
    ; ring 0, stack has error code. From V86: the monitor.
    push ebp
    mov ebp, esp
    push eax
    push ebx
    push ds
    mov ax, 0x10
    mov ds, ax
    test dword [ebp + 16], 0x20000     ; VM in the saved EFLAGS?
    jnz .v86
    inc dword [gp_count]
    mov eax, [ebp + 4]
    mov [gp_err], eax
    mov eax, [gp_resume]
    mov [ebp + 8], eax                 ; resume address
    mov dword [ebp + 12], 0x08         ; in ring 0 code
    pop ds
    pop ebx
    pop eax
    pop ebp
    add esp, 4
    ; if we came from ring 3 the frame also has ss:esp; IRET to ring 0 ignores them
    iretd
.v86:
    ; Read the instruction at the V86 cs:ip.
    movzx eax, word [ebp + 12]         ; cs
    shl eax, 4
    add eax, [ebp + 8]                 ; + ip
    mov bx, 0x18
    push es
    mov es, bx
    cmp byte [es:eax], 0xCD
    jne .v86stop
    movzx ebx, byte [es:eax + 1]
    mov [v86_int], ebx
    pop es
    mov eax, [ebp - 4]                 ; the V86 eax
    mov [v86_ax], ax
    jmp v86_done
.v86stop:
    pop es
    jmp v86_done

pf_handler:
    push eax
    push ebx
    push ds
    mov ax, 0x10
    mov ds, ax
    inc dword [pf_count]
    mov eax, cr2
    mov [pf_cr2], eax
    ; map the page: PTE 0x300 -> physical 0x300000
    mov ebx, [pd_lin]
    sub ebx, [base]
    mov dword [ebx + 0x1000 + 0x300 * 4], 0x300007
    invlpg [fs:0x300000]
    pop ds
    pop ebx
    pop eax
    add esp, 4                 ; error code
    iretd

bits 16
pm16:
    mov ax, 0x28
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov eax, cr0
    and al, 0xFE
    mov cr0, eax
    db 0xEA
    dw rm_back
rm_cs: dw 0
rm_back:
    mov ax, cs
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, [rm_sp]
    lidt [rm_idtr]
    sti
    mov ah, 9
    mov dx, msg
    int 21h
    mov ax, 4C00h
    int 21h

v86code:
    ; Real-mode code running in V86 mode.
    mov ax, 0x4321
    int 0x21                   ; IOPL 0: #GP to the monitor
    jmp $

align 8
gdt:
    dq 0
    db 0xFF,0xFF,0,0,0,0x9A,0xCF,0      ; 08 code32 ring 0
    db 0xFF,0xFF,0,0,0,0x92,0xCF,0      ; 10 data32 ring 0
    db 0xFF,0xFF,0,0,0,0x92,0xCF,0      ; 18 flat data (base 0)
    db 0xFF,0xFF,0,0,0,0x9A,0x00,0      ; 20 code16
    db 0xFF,0xFF,0,0,0,0x92,0x00,0      ; 28 data16
    db 0x67,0,0,0,0,0x89,0,0            ; 30 TSS 1
    db 0xFF,0xFF,0,0,0,0xFA,0xCF,0      ; 38 code32 ring 3
    db 0xFF,0xFF,0,0,0,0xF2,0xCF,0      ; 40 data32 ring 3
    dw 0, 0x08                          ; 48 call gate (386), DPL 3 -> 08:gate_target
    db 0, 0xEC
    dw 0
    db 0x67,0,0,0,0,0x89,0,0            ; 50 TSS 2
gdt_end:
gdtr: dw gdt_end - gdt - 1
      dd 0
idtr: dw 256 * 8 - 1
      dd 0
rm_idtr: dw 0x3FF
      dd 0
base: dd 0
pd_lin: dd 0
rm_sp: dw 0
r0_esp: dd 0
gp_count: dd 0
gp_err: dd 0
gp_resume: dd 0
pf_count: dd 0
pf_cr2: dd 0
r3_int_cpl: db 0xFF
r3_int_val: dd 0
gate_cpl: db 0xFF
v86_int: dd 0
v86_ax: dw 0
task2_ran: db 0
msg: db 'PM test: entry='
res: db '------'
     db 13,10,'$'
align 16
tss1: times 0x68 db 0
tss2: times 0x68 db 0
idt: times 256 * 8 db 0
    times 512 db 0
r3_stack_top:
    times 512 db 0
v86_stack_top:
    times 512 db 0
task2_stack_top:
    times 1024 db 0
stack_top:
pagearea: times 0x3000 db 0
