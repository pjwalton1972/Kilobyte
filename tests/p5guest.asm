; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; A 64K "BIOS" that exercises the Pentium's system features and writes what it
; sees to port E9: the same file runs in QEMU and in CpuX86 (p5guest.cpp).
;   nasm -f bin -o p5guest.bin p5guest.asm
cpu 586
org 0xF0000

STACK   equ 0x9000
PD      equ 0x100000            ; page directory, then two page tables
PT0     equ 0x101000
TSS     equ 0x8000
VSTACK  equ 0x700               ; the V86 program's segment for its stack
DATA    equ 0x20000

bits 32
%macro PRINT 1
        call puts
        db %1, 0
%endmacro
; Run what follows up to END_TRY; an exception is logged and ends it.
%macro TRY 1
        PRINT %1
        mov dword [resume], %%after
        mov dword [mode], 0
%push try
%define %$after %%after
        jmp %%go
%%after: jmp %$end
%%go:
%endmacro
%macro END_TRY 0
%$end:
        call newline
%pop
%endmacro

main32:
        mov ax, 16
        mov ds, ax
        mov es, ax
        mov ss, ax
        mov fs, ax
        mov gs, ax
        mov esp, STACK
        ; IDT at 0x6000: 256 gates to stubs
        mov edi, 0x6000
        mov ebx, stubs
        mov ecx, 256
.idt:   mov eax, ebx
        and eax, 0xFFFF
        or eax, 8 << 16
        stosd
        mov eax, ebx
        and eax, 0xFFFF0000
        or eax, 0xEE00
        stosd
        add ebx, stub_size
        loop .idt
        lidt [idtr]
        ; TSS with an I/O map that allows everything and a redirection bitmap
        mov edi, TSS
        mov ecx, 0x2100 / 4
        xor eax, eax
        rep stosd
        mov dword [TSS + 4], STACK
        mov word [TSS + 8], 16
        mov word [TSS + 0x66], 0x68 + 32
        mov byte [TSS + 0x68 + 32 + 0x2000], 0xFF
        ; INT 41h goes to the protected-mode handler, the rest straight through
        mov byte [TSS + 0x68 + 8], 2
        mov dword [0x40 * 4], 0xF0000000 + (v86int40 - 0xF0000)
        mov dword [0x41 * 4], 0xF0000000 + (v86int40 - 0xF0000)
        mov ax, 40
        ltr ax
        fninit

; ------------------------------------------------ identity
        PRINT "cpuid0 "
        xor eax, eax
        cpuid
        call hex
        mov eax, ebx
        call hex
        mov eax, edx
        call hex
        mov eax, ecx
        call hex
        call newline
        PRINT "cpuid1 "
        mov eax, 1
        cpuid
        call hex
        mov eax, edx
        call hex
        call newline
        TRY "cmov "
        db 0x0F, 0x44, 0xC0
        END_TRY
        TRY "sysenter "
        db 0x0F, 0x34
        END_TRY
        TRY "ud2 "
        db 0x0F, 0x0B
        END_TRY
        TRY "rsm "
        db 0x0F, 0xAA
        END_TRY
        TRY "cmpxchg8b reg "
        db 0x0F, 0xC7, 0xC8
        END_TRY
        TRY "lock cmpxchg8b reg "
        db 0xF0, 0x0F, 0xC7, 0xC8
        END_TRY
        TRY "fcmovb "
        db 0xDA, 0xC0
        END_TRY
        TRY "fcomi "
        db 0xDB, 0xF0
        END_TRY
        TRY "sse "
        db 0x0F, 0x28, 0xC0
        END_TRY

; ------------------------------------------------ control registers
%assign b 0
%rep 9
        TRY "cr4 bit "
        mov eax, b
        call hex
        mov eax, 1 << b
        mov cr4, eax
        mov eax, cr4
        call hex
        END_TRY
%assign b b+1
%endrep
        xor eax, eax
        mov cr4, eax
        TRY "cr0 NW without CD "
        mov eax, cr0
        and eax, 0x9FFFFFFF
        or eax, 0x20000000
        mov cr0, eax
        END_TRY
        TRY "cr0 "
        mov eax, cr0
        and eax, ~0x60000000
        or eax, 0x20            ; NE
        mov cr0, eax
        mov eax, cr0
        call hex
        END_TRY
        TRY "cr1 "
        db 0x0F, 0x20, 0xC8
        END_TRY
        TRY "mov tr6 "
        db 0x0F, 0x24, 0xF0
        END_TRY

; ------------------------------------------------ model-specific registers
        TRY "rdmsr bad "
        mov ecx, 0x1234
        rdmsr
        END_TRY
        TRY "wrmsr bad "
        mov ecx, 0x1234
        wrmsr
        END_TRY
        TRY "tsc "
        rdtsc
        mov ebx, eax
        mov esi, edx
        rdtsc
        sub eax, ebx
        sbb edx, esi
        mov eax, edx
        call hex
        END_TRY
        TRY "tsc write "
        mov ecx, 0x10
        mov eax, 0x12345678
        mov edx, 0x9A
        wrmsr
        rdtsc
        mov eax, edx
        call hex
        END_TRY
        TRY "rdtsc ring 3 "
        mov esi, u_rdtsc
        xor ebx, ebx
        call ring3
        END_TRY
        mov eax, 4              ; TSD
        mov cr4, eax
        TRY "rdtsc ring 3 TSD "
        mov esi, u_rdtsc
        xor ebx, ebx
        call ring3
        END_TRY
        TRY "rdmsr ring 3 "
        mov esi, u_rdmsr
        xor ebx, ebx
        call ring3
        END_TRY
        TRY "mov dr ring 3 "
        mov esi, u_movdr
        xor ebx, ebx
        call ring3
        END_TRY
        xor eax, eax
        mov cr4, eax

; ------------------------------------------------ MMX and the FPU
        TRY "mmx "
        mov eax, 0x7FFF8001
        movd mm0, eax
        punpckldq mm0, mm0
        paddsw mm0, mm0
        movd eax, mm0
        call hex
        END_TRY
        emms
        TRY "mmx EM "
        mov eax, cr0
        or eax, 4
        mov cr0, eax
        paddb mm0, mm1
        END_TRY
        TRY "fpu EM "
        fld1
        END_TRY
        TRY "emms EM TS "
        mov eax, cr0
        or eax, 8
        mov cr0, eax
        emms
        END_TRY
        TRY "mmx TS "
        mov eax, cr0
        and eax, ~4
        mov cr0, eax
        paddb mm0, mm1
        END_TRY
        TRY "mmx TS memory fault "
        paddb mm0, [0xFFFFFFFC]
        END_TRY
        clts
        fninit
        TRY "mmx pending error "
        push dword 0x37B
        fldcw [esp]
        pop eax
        fldz
        fld1
        fdivrp st1
        nop
        paddb mm0, mm1
        END_TRY
        TRY "fwait pending error "
        fwait
        END_TRY
        TRY "fnstsw pending error "
        fnstsw ax
        movzx eax, ax
        call hex
        fnclex
        fnstsw ax
        movzx eax, ax
        call hex
        fninit
        END_TRY

; ------------------------------------------------ alignment
        mov eax, cr0
        or eax, 0x40000
        mov cr0, eax
        TRY "misaligned ring 0 "
        pushfd
        or dword [esp], 0x40000
        popfd
        mov eax, [DATA + 1]
        PRINT "ok"
        END_TRY
%macro ACT 2
        TRY %1
        mov esi, %2
        mov ebx, 0x40000
        call ring3
        END_TRY
%endmacro
        ACT "AC dword ", u_ac4
        ACT "AC word ", u_ac2
        ACT "AC store ", u_acs
        ACT "AC qword ", u_ac8
        ACT "AC aligned ", u_acok
        ACT "AC push ", u_acp
        ACT "AC m80 ", u_ac80
        mov eax, cr0
        and eax, ~0x40000
        mov cr0, eax
        ACT "AC with AM clear ", u_ac4

; ------------------------------------------------ 4 MB pages
        mov edi, PD
        mov ecx, 0x3000 / 4
        xor eax, eax
        rep stosd
        mov eax, 7
        mov edi, PT0
        mov ecx, 1024
.pt:    stosd
        add eax, 0x1000
        loop .pt
        mov dword [PD], PT0 + 7
        mov dword [PD + 4], 0x87        ; 4 MB at 4M -> physical 0
        mov dword [PD + 8], 0x85        ; 8M: read only, user
        mov dword [PD + 12], 0x83       ; 12M: supervisor
        mov dword [PD + 16], 0x1087     ; 16M: a reserved bit
        mov dword [PD + 20], 0x400087   ; 20M -> physical 4M
        mov dword [0x220000], 0xCAFEF00D
        mov eax, 0x10
        mov cr4, eax
        mov eax, PD
        mov cr3, eax
        mov eax, cr0
        or eax, 0x80010000      ; PG, WP
        mov cr0, eax
        TRY "4M read "
        mov eax, [0x620000]
        call hex
        mov eax, [PD + 4]
        call hex
        END_TRY
        TRY "4M write "
        mov dword [0x620004], 0x55
        mov eax, [0x220004]
        call hex
        mov eax, [PD + 4]
        call hex
        END_TRY
        TRY "4M write to read-only "
        mov dword [0x820000], 1
        END_TRY
        TRY "4M not present "
        mov eax, [0x2000000]
        END_TRY
        TRY "4M reserved bit "
        mov eax, [0x1000000]
        END_TRY
        TRY "4M remap and invlpg "
        mov eax, [0x1420000]
        mov dword [PD + 20], 0x87
        invlpg [0x1400000]
        mov eax, [0x1620000 - 0x200000 + 0x200000]
        mov eax, [0x1400000 + 0x220000]
        call hex
        END_TRY
        TRY "4K remap and invlpg "
        mov eax, [0x220000]
        mov dword [PT0 + 0x220 * 4], 0x221007
        mov dword [0x221000], 0x11223344
        invlpg [0x220000]
        mov eax, [0x220000]
        call hex
        END_TRY
        TRY "4M supervisor page from ring 3 "
        mov esi, u_rdsup
        xor ebx, ebx
        call ring3
        END_TRY
        TRY "PSE off "
        xor eax, eax
        mov cr4, eax
        mov dword [0x7F000], 0x70007    ; a page table at physical 0 is what 0x87 means now
        mov eax, [0x620000]
        PRINT "read"
        END_TRY
        mov eax, cr0
        and eax, 0x7FFEFFFF
        mov cr0, eax

; ------------------------------------------------ debug registers
        xor eax, eax
        mov dr6, eax
        mov eax, dr6
        PRINT "dr6 "
        call hex
        mov eax, 0xFFFFFFFF
        mov dr6, eax
        mov eax, dr6
        call hex
        xor eax, eax
        mov dr7, eax
        mov eax, dr7
        call hex
        mov dr6, eax
        call newline
        TRY "execute breakpoint "
        mov dword [mode], 1
        mov eax, bp1
        mov dr0, eax
        mov eax, 0x00000402
        mov dr7, eax
        xor ebx, ebx
bp1:    inc ebx
        mov eax, ebx
        call hex
        END_TRY
%macro DATABP 3                 ; name, length and type bits, instructions
        TRY %1
        mov dword [mode], 1
        mov eax, DATA + 8
        mov dr1, eax
        mov eax, 0x00000408 | (%2 << 20)
        mov dr7, eax
        %3
        nop
        nop
        xor eax, eax
        mov dr7, eax
        END_TRY
%endmacro
        DATABP "write dword, watched ", 0xD, {mov [DATA + 8], eax}
        DATABP "write byte in dword ", 0xD, {mov [DATA + 11], al}
        DATABP "write after dword ", 0xD, {mov [DATA + 12], al}
        DATABP "write overlapping from below ", 0xD, {mov [DATA + 5], eax}
        DATABP "read, watching writes ", 0xD, {mov eax, [DATA + 8]}
        DATABP "read, watching both ", 0xF, {mov eax, [DATA + 8]}
        DATABP "word at byte watch ", 0x1, {mov [DATA + 7], ax}
        DATABP "word at word watch ", 0x5, {mov [DATA + 9], ax}
        DATABP "qword write ", 0xD, {movq [DATA + 4], mm0}
        DATABP "push ", 0xD, {call pushtest}
        emms
        TRY "rep stos over a breakpoint "
        mov dword [mode], 1
        mov eax, DATA + 8
        mov dr1, eax
        mov eax, 0x00D00408
        mov dr7, eax
        mov edi, DATA
        mov ecx, 5
        xor eax, eax
        rep stosd
        xor eax, eax
        mov dr7, eax
        END_TRY
        TRY "single step "
        mov dword [mode], 2
        pushfd
        or dword [esp], 0x100
        popfd
        nop
        inc eax
        pushfd
        and dword [esp], ~0x100
        popfd
        nop
        END_TRY
        TRY "single step rep "
        mov dword [mode], 2
        mov edi, DATA
        mov ecx, 3
        pushfd
        or dword [esp], 0x100
        popfd
        rep stosb
        pushfd
        and dword [esp], ~0x100
        popfd
        END_TRY
        TRY "single step int "
        mov dword [mode], 2
        pushfd
        or dword [esp], 0x100
        popfd
        int 0x50
        nop
        pushfd
        and dword [esp], ~0x100
        popfd
        END_TRY
        TRY "general detect "
        mov eax, 0x2400
        mov dr7, eax
        mov eax, dr0
        END_TRY
        mov eax, dr7
        call hex
        xor eax, eax
        mov dr6, eax
        call newline
        TRY "dr4 "
        mov eax, dr4
        call hex
        END_TRY
        TRY "dr4 DE "
        mov eax, 8
        mov cr4, eax
        mov eax, dr4
        END_TRY
        TRY "I/O breakpoint "
        mov dword [mode], 1
        mov eax, 0x80
        mov dr2, eax
        mov eax, 0x02000420
        mov dr7, eax
        out 0x80, al
        nop
        xor eax, eax
        mov dr7, eax
        END_TRY
        xor eax, eax
        mov cr4, eax
        mov dr7, eax
        mov dr6, eax
        TRY "icebp "
        mov dword [mode], 1
        db 0xF1
        END_TRY
        TRY "fault's RF "
        mov eax, [0xFFFFFFFE]
        END_TRY

; ------------------------------------------------ protected-mode virtual interrupts
%macro PVI 4                    ; name, CR4, extra flags, code
        TRY %1
        mov eax, %2
        mov cr4, eax
        mov ebx, %3
        mov esi, %4
        call ring3
        END_TRY
%endmacro
        PVI "ring 3 cli, no PVI ", 0, 0, u_cli
        PVI "ring 3 cli PVI ", 2, 0x80000, u_cli
        PVI "ring 3 sti PVI ", 2, 0, u_sti
        PVI "ring 3 sti PVI VIP ", 2, 0x100000, u_sti
        PVI "ring 3 popf PVI ", 2, 0x80000, u_popf

; ------------------------------------------------ virtual-8086 mode
%macro V86 4                    ; name, CR4, flags, code
        TRY %1
        mov eax, %2
        mov cr4, eax
        mov ebx, %3
        mov esi, %4
        call v86
        END_TRY
%endmacro
        V86 "v86 cli ", 0, 0x200, v_cli
        V86 "v86 cli IOPL 3 ", 0, 0x3200, v_cli
        V86 "v86 cli VME ", 1, 0x80200, v_cli
        V86 "v86 cli VME IOPL 3 ", 1, 0x83200, v_cli
        V86 "v86 sti VME ", 1, 0x200, v_sti
        V86 "v86 sti VME VIP ", 1, 0x100200, v_sti
        V86 "v86 pushf ", 0, 0x200, v_pushf
        V86 "v86 pushf VME VIF ", 1, 0x80000, v_pushf
        V86 "v86 pushf VME no VIF ", 1, 0x200, v_pushf
        V86 "v86 pushf VME IOPL 3 ", 1, 0x3200, v_pushf
        V86 "v86 pushfd VME ", 1, 0x200, v_pushfd
        V86 "v86 popf VME IF ", 1, 0, v_popfi
        V86 "v86 popf VME no IF ", 1, 0x80200, v_popf0
        V86 "v86 popf VME IF VIP ", 1, 0x100000, v_popfi
        V86 "v86 popf VME TF ", 1, 0, v_popft
        V86 "v86 popfd VME ", 1, 0, v_popfd
        V86 "v86 int no VME ", 0, 0x200, v_int40
        V86 "v86 int no VME IOPL 3 ", 0, 0x3200, v_int40
        V86 "v86 int VME ", 1, 0x80200, v_int40
        V86 "v86 int VME IOPL 3 ", 1, 0x3200, v_int40
        V86 "v86 int to protected VME ", 1, 0x200, v_int41
        V86 "v86 int to protected VME IOPL 3 ", 1, 0x3200, v_int41
        V86 "v86 int3 VME ", 1, 0x200, v_int3
        V86 "v86 iret VME ", 1, 0, v_iret
        V86 "v86 iret VME VIP ", 1, 0x100000, v_iret
        V86 "v86 iretd VME ", 1, 0, v_iretd
        V86 "v86 hlt ", 1, 0x3200, v_hlt
        V86 "v86 cmpxchg8b rdtsc ", 1, 0x3200, v_misc
        ; Last, as QEMU doesn't refuse this and is lost.
        TRY "cr0 PG without PE "
        mov eax, cr0
        and eax, 0x7FFFFFFE
        or eax, 0x80000000
        mov cr0, eax
        END_TRY
        PRINT "end"
        call newline
        mov al, 0
        out 0xF4, al
        cli
        hlt

pushtest:                       ; a push to the watched dword
        mov ebx, esp
        mov esp, DATA + 12
        push eax
        mov esp, ebx
        ret

; Ring 3 code at ESI, with the flags in EBX.
ring3:
        push dword 0x23
        push dword 0x7F00
        or ebx, 2
        push ebx
        push dword 0x1B
        push esi
        iretd
u_rdtsc: rdtsc
        xor eax, eax
        db 0x0F, 0x0B
u_rdmsr: mov ecx, 0x10
        rdmsr
u_movdr: mov eax, dr0
u_ac4:  mov eax, [ss:DATA + 2]
        xor eax, eax
        db 0x0F, 0x0B
u_ac2:  mov ax, [ss:DATA + 1]
u_acs:  mov [ss:DATA + 3], eax
u_ac8:  fld qword [ss:DATA + 4]
        fstp st0
        db 0x0F, 0x0B
u_ac80: fld tword [ss:DATA + 4]
        fstp st0
        db 0x0F, 0x0B
u_acok: mov eax, [ss:DATA]
        mov ax, [ss:DATA + 2]
        mov al, [ss:DATA + 3]
        xor eax, eax
        db 0x0F, 0x0B
u_acp:  dec esp
        push eax
u_rdsup: mov eax, [ss:0xC20000]
u_cli:  cli
        mov eax, 1
        db 0x0F, 0x0B
u_sti:  sti
        mov eax, 1
        db 0x0F, 0x0B
u_popf: push dword 0x202
        popfd
        mov eax, 1
        db 0x0F, 0x0B

; Virtual-8086 code at ESI, with the flags in EBX.
v86:
        push dword 0            ; gs fs ds es
        push dword 0
        push dword 0
        push dword 0
        push dword VSTACK
        push dword 0xF00
        or ebx, 0x20002
        push ebx
        push dword 0xF000
        and esi, 0xFFFF
        push esi
        xor eax, eax
        xor ebx, ebx
        iretd
bits 16
v_cli:  cli
        mov ax, 1
        db 0x0F, 0x0B
v_sti:  sti
        mov ax, 1
        db 0x0F, 0x0B
v_pushf: pushf
        pop ax
        db 0x0F, 0x0B
v_pushfd: pushfd
        pop eax
        db 0x0F, 0x0B
v_popfi: push word 0x0ED7
        popf
        mov ax, 1
        db 0x0F, 0x0B
v_popf0: push word 0x3000
        popf
        mov ax, 1
        db 0x0F, 0x0B
v_popft: push word 0x0100
        popf
        mov ax, 1
        db 0x0F, 0x0B
v_popfd: push dword 0x0200
        popfd
        mov ax, 1
        db 0x0F, 0x0B
v_int40: int 0x40
        mov cx, 1
        db 0x0F, 0x0B
v_int41: int 0x41
        mov cx, 1
        db 0x0F, 0x0B
v_int3: int3
        db 0x0F, 0x0B
v_iret: push word 0x0200
        push cs
        push word v_iret2 - 0xF0000
        iret
v_iret2: mov ax, 1
        db 0x0F, 0x0B
v_iretd: push dword 0x0200
        push dword 0xF000
        push dword v_iret2 - 0xF0000
        iretd
v_hlt:  hlt
v_misc: xor eax, eax
        xor edx, edx
        cmpxchg8b [ss:0]
        rdtsc
        mov ax, 2
        db 0x0F, 0x0B
; The V86 program's own handler: what flags were pushed, and what they are now.
v86int40:
        push bp
        mov bp, sp
        mov ax, [bp + 6]
        pop bp
        shl eax, 16
        pushf
        pop ax
        iret
bits 32

; ------------------------------------------------ exceptions
%macro STUB 1
%%s:
%if %1 == 8 || (%1 >= 10 && %1 <= 14) || %1 == 17
        nop
        nop
%else
        push byte 0
%endif
        push dword %1
        jmp near exception
        times stub_size - ($ - %%s) db 0x90
%endmacro
stub_size equ 16
        align 16
stubs:
%assign v 0
%rep 256
        STUB v
%assign v v+1
%endrep

; Stack: pushad (32), vector, error, eip, cs, eflags, esp, ss
exception:
        pushad
        mov ebp, esp
        mov ax, 16
        mov ds, ax
        mov es, ax
        cmp dword [ebp + 32], 0x50
        je .out
        PRINT "["
        mov eax, [ebp + 32]
        call hex
        mov eax, [ebp + 36]
        call hex
        mov eax, [ebp + 44]
        call hex
        mov eax, [ebp + 40]
        test dword [ebp + 48], 0x20000
        jz .flat
        add eax, 0xF0000
.flat:  mov ebx, [resume]
        sub eax, ebx
        call hex
        mov eax, [ebp + 48]
        call hex
        mov eax, [ebp + 28]
        call hex
        cmp dword [ebp + 32], 14
        jne .nopf
        mov eax, cr2
        call hex
.nopf:  cmp dword [ebp + 32], 1
        jne .nodb
        mov eax, dr6
        call hex
        mov eax, [ebp + 24]
        call hex
        mov eax, dr7
        test eax, 0x2000
        jnz .nodb
        xor eax, eax
        mov dr6, eax
.nodb:  PRINT "] "
        cmp dword [mode], 0
        je .stop
        cmp dword [ebp + 32], 1
        jne .stop
        cmp dword [mode], 1
        jne .out
        or dword [ebp + 48], 0x10000
.out:   popad
        add esp, 8
        iretd
.stop:  mov esp, STACK
        xor eax, eax
        mov dr7, eax
        push dword 2
        popfd
        jmp [resume]

; ------------------------------------------------ printing
putc:   out 0xE9, al
        ret
newline: push eax
        mov al, 10
        call putc
        pop eax
        ret
puts:   xchg esi, [esp]
        push eax
.n:     mov al, [cs:esi]
        inc esi
        or al, al
        jz .d
        call putc
        jmp .n
.d:     pop eax
        xchg esi, [esp]
        ret
hex:    pushad
        mov ecx, 8
        mov edx, eax
.n:     rol edx, 4
        mov eax, edx
        and eax, 15
        add al, '0'
        cmp al, '9'
        jbe .p
        add al, 39
.p:     call putc
        loop .n
        mov al, ' '
        call putc
        popad
        ret

        align 8
GDTR    equ 0x5000              ; the GDT is copied to RAM there
resume  equ 0x7000
mode    equ 0x7004
gdt:    dq 0
        dq 0x00CF9B000000FFFF   ; 08 code
        dq 0x00CF93000000FFFF   ; 10 data
        dq 0x00CFFB000000FFFF   ; 18 user code
        dq 0x00CFF3000000FFFF   ; 20 user data
        dq 0x00008900800020FF   ; 28 TSS
gdt_end:
gdtr:   dw gdt_end - gdt - 1
        dd GDTR
idtr:   dw 0x7FF
        dd 0x6000

bits 16
start16:
        cli
        xor ax, ax
        mov es, ax
        mov di, GDTR
        mov si, word gdt - 0xF0000
        mov cx, (gdt_end - gdt) / 2
        cld
        cs rep movsw
        o32 lgdt [cs:word gdtr - $$]
        in al, 0x92             ; A20 on
        or al, 2
        out 0x92, al
        mov eax, cr0
        or al, 1
        mov cr0, eax
        jmp dword 8:main32

        times 0xFFF0 - ($ - $$) db 0xFF
        jmp 0xF000:(start16 - $$)
        times 0x10000 - ($ - $$) db 0xFF
