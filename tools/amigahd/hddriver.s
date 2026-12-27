| SPDX-License-Identifier: GPL-3.0-or-later
| Copyright (C) 2026 Pete Walton
| The driver in the ROM of Kilobyte's hard disk board for the Amiga 500 and
| 500 Plus: a DiagArea, as Zorro II boards that can be started from have, with
| an exec device in it. The emulator does the work (machines/amiga/hdboard.cpp):
| an IORequest's address goes to the board, and it's done by the next instruction.
| Made into machines/amiga/hddriver.h by tools/amigahd/make.sh.

R_IO    = 0x4000                | the address of an IORequest: do it
R_PART  = 0x4004                | the address of a partition's record (below): fill it in
R_FS    = 0x4008                | the same, its file system's memory in it: load it there
R_HOLD  = 0x400C                | not 0: the last request isn't to be replied to

P_INDEX = 0                     | word: the partition wanted; then 1 if there is one
P_PRI   = 4                     | its boot priority, -128 not to start from it
P_FSSIZE = 8                    | what its own file system needs, 0 if it has none
P_FSMEM = 12
P_FSFLAGS = 20                  | the DeviceNode's fields it changes
P_FSNODE = 24                   | type, task, lock, handler, stack, priority, startup, seglist, globvec
P_NAME  = 60
P_PACKET = 92                   | for MakeDosNode
P_SIZE  = 256

        .text
diag:   .byte 0x90,0            | word wide, used when the board's configured
        .word end-diag,diagpt-diag,bootpt-diag,name-diag,0,0

| Starting from a partition: dos.library takes over.
bootpt: lea dosname(%pc),%a1
        jsr -96(%a6)            | FindResident
        tst.l %d0
        beq 1f
        move.l %d0,%a0
        move.l 22(%a0),%a0
        jsr (%a0)
1:      rts

| a0 the board, a2 this code's copy in memory, a3 its ConfigDev
diagpt: movem.l %d1/%a1,-(%sp)
        lea board(%pc),%a1
        move.l %a0,(%a1)+
        move.l %a3,(%a1)
        lea fixes(%pc),%a1
        move.l %a2,%d1
1:      move.w (%a1)+,%d0
        beq 2f
        add.l %d1,(%a2,%d0.w)
        bra 1b
2:      movem.l (%sp)+,%d1/%a1
        moveq #1,%d0
        rts

fixes:  .word rt1-diag,rt2-diag,rt3-diag,rt4-diag,rt5-diag,0
board:  .long 0
confdev: .long 0

rom:    .word 0x4AFC
rt1:    .long rom-diag
rt2:    .long end-diag
        .byte 1,1,3,20          | at a cold start, version 1, a device, priority 20
rt3:    .long name-diag
rt4:    .long idstr-diag
rt5:    .long init-diag

name:   .asciz "kbhd.device"
idstr:  .asciz "kbhd 1.0 (27.12.2026)\r\n"
dosname: .asciz "dos.library"
expname: .asciz "expansion.library"
        .even

init:   movem.l %d2-%d7/%a2-%a6,-(%sp)
        lea functions(%pc),%a0
        sub.l %a1,%a1
        sub.l %a2,%a2
        moveq #80,%d0
        moveq #0,%d1
        jsr -84(%a6)            | MakeLibrary
        tst.l %d0
        beq idone
        move.l %d0,%a1
        move.b #3,8(%a1)
        lea name(%pc),%a0
        move.l %a0,10(%a1)
        move.b #6,14(%a1)
        move.w #1,20(%a1)
        clr.w 22(%a1)
        lea idstr(%pc),%a0
        move.l %a0,24(%a1)
        jsr -432(%a6)           | AddDevice

        lea expname(%pc),%a1
        moveq #0,%d0
        jsr -552(%a6)           | OpenLibrary
        move.l %d0,%d6
        beq idone
        move.l %d0,%a5
        move.l %a6,%d5
        moveq #0,%d7
part:   move.l %d5,%a6
        move.l #P_SIZE,%d0
        move.l #0x10001,%d1
        jsr -198(%a6)           | AllocMem: the names in it are kept
        tst.l %d0
        beq idone
        move.l %d0,%a4
        move.w %d7,P_INDEX(%a4)
        move.l board(%pc),%a3
        move.l %a4,R_PART(%a3)
        tst.w P_INDEX(%a4)
        beq nomore
        move.l P_FSSIZE(%a4),%d0
        beq 1f
        moveq #1,%d1
        jsr -198(%a6)
        move.l %d0,P_FSMEM(%a4)
        beq next
        move.l %a4,R_FS(%a3)
1:      lea P_PACKET(%a4),%a0
        lea P_NAME(%a4),%a1
        move.l %a1,(%a0)
        lea name(%pc),%a1
        move.l %a1,4(%a0)
        move.l %a5,%a6
        jsr -144(%a6)           | MakeDosNode
        move.l %d5,%a6
        tst.l %d0
        beq next
        move.l %d0,%a2
        | what its file system changes in the node, from dn_Type on
        lea P_FSNODE(%a4),%a0
        lea 4(%a2),%a1
        move.l P_FSFLAGS(%a4),%d1
        moveq #8,%d2
2:      move.l (%a0)+,%d3
        lsr.l #1,%d1
        bcc 3f
        move.l %d3,(%a1)
3:      addq.l #4,%a1
        dbf %d2,2b

        cmp.w #36,20(%a6)
        blt old
        move.l P_PRI(%a4),%d0
        moveq #0,%d1
        move.l %a2,%a0
        move.l confdev(%pc),%a1
        cmp.l #-128,%d0
        bne 4f
        sub.l %a1,%a1
4:      move.l %a5,%a6
        jsr -36(%a6)            | AddBootNode
        bra next
| Kickstart 1.3 has no AddBootNode: the same by hand
old:    moveq #20,%d0
        move.l #0x10001,%d1
        jsr -198(%a6)
        tst.l %d0
        beq next
        move.l %d0,%a1
        move.b #16,8(%a1)
        move.b P_PRI+3(%a4),9(%a1)
        move.l confdev(%pc),10(%a1)
        move.l %a2,16(%a1)
        lea 74(%a5),%a0         | the list of what's to be mounted
        jsr -132(%a6)           | Forbid
        jsr -270(%a6)           | Enqueue
        jsr -138(%a6)           | Permit
next:   addq.w #1,%d7
        bra part
nomore: move.l %a4,%a1
        move.l #P_SIZE,%d0
        jsr -210(%a6)           | FreeMem
        move.l confdev(%pc),%a0
        bclr #1,14(%a0)         | the board has its driver
idone:  movem.l (%sp)+,%d2-%d7/%a2-%a6
        moveq #0,%d0
        rts

functions: .word -1
        .word open-functions,close-functions,null-functions,null-functions,beginio-functions,abortio-functions,-1

open:   tst.l %d0
        bne 1f
        addq.w #1,32(%a6)
        bclr #3,14(%a6)
        lea 34(%a6),%a0
        move.l %a0,24(%a1)
        clr.b 31(%a1)
        move.b #7,8(%a1)
        moveq #0,%d0
        rts
1:      move.b #-1,31(%a1)
        moveq #-1,%d0
        rts
close:  subq.w #1,32(%a6)
null:   moveq #0,%d0
        rts
abortio: moveq #-1,%d0
        rts

beginio: move.b #5,8(%a1)
        move.l board(%pc),%a0
        move.l %a1,R_IO(%a0)
        tst.w R_HOLD(%a0)
        bne 1f
        btst #0,30(%a1)         | IOF_QUICK
        bne 1f
        move.l %a6,-(%sp)
        move.l 4.w,%a6
        jsr -378(%a6)           | ReplyMsg
        move.l (%sp)+,%a6
1:      rts
        .even
end:
