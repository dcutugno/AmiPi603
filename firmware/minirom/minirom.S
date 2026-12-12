/* SPDX-License-Identifier: MPL-2.0 */
/*
    Replacement for the flash of the Blizzard PPC under the AmigaPPC fork of Emu68: what AmigaOS 4.1 needs of it
    and nothing else. Own code, written from the observed behaviour of the board (hardware observation, 2026-12-09):

      - Kickstart 3.1 finds 0x1111 at 0x00f00000 and calls 0x00f00002 before exec exists, return address in a5;
      - exec finds the resident tags below when it scans 0x00f00000;
      - the memory of the board is one block from 0x40000000, added with attributes 0x505 and priority 40, short
        of its last 512KB: the OS 4 loader writes the ROM image for MapROM right behind the block it finds
        (A1200: with a megabyte left out the 68k came out of the MapROM reset at PC 0);
      - the OS 4 loader looks for the board in the expansion list: manufacturer 8512 (phase5), product 110.

    The size of the memory comes from a register of the emulator (0x00f60040, in units of 16MB), not from probing.
    No SCSI driver, no ppc.library, no 68040/68060 libraries, no settings menu, no checksum.

    GNU as, m68k. Linked at 0x00f00000; firmware/minirom/build.sh.
*/
        .equ    REG_INT_LVL, 0x00f60038
        .equ    REG_RAMSIZE, 0x00f60040
        .equ    RAM_BASE, 0x40000000
        .equ    RAM_TAIL, 0x00080000            /* the OS 4 loader puts its ROM image right behind the block */

        .equ    AddMemList, -618
        .equ    OpenLibrary, -552
        .equ    CloseLibrary, -414
        .equ    AllocConfigDev, -48             /* expansion.library */
        .equ    AddConfigDev, -30

        .text
        .globl  rom
rom:    .word   0x1111
        /* before exec: no stack, no memory, d5 is the checksum the Kickstart is summing: nothing but a5 and the
           board are touched. The board passes interrupt levels on while their bits here are clear. */
        move.b  #0xff,REG_INT_LVL
        jmp     (%a5)

        .macro  resident name, pri, init, end
        .align  2
1:      .word   0x4afc
        .long   1b, \end
        .byte   0x02, 1, 0, \pri                /* RTF_SINGLETASK, version 1, NT_UNKNOWN */
        .long   \name, \name, \init
        .endm

        resident memname, 120, meminit, memend
memname: .asciz "amigappc.memory"
        .align  2
meminit:
        movem.l %d1-%d2/%a0-%a1/%a6,-(%sp)
        moveq   #0,%d0
        move.b  REG_RAMSIZE,%d0                 /* 16MB units; 0 on a board without the register: add nothing */
        beq.s   1f
        swap    %d0
        lsl.l   #8,%d0
        sub.l   #RAM_TAIL,%d0
        move.l  #0x505,%d1                      /* MEMF_PUBLIC | MEMF_FAST | MEMF_LOCAL | MEMF_KICK */
        moveq   #40,%d2
        lea     RAM_BASE,%a0
        sub.l   %a1,%a1
        move.l  4.w,%a6
        jsr     AddMemList(%a6)
1:      movem.l (%sp)+,%d1-%d2/%a0-%a1/%a6
        moveq   #0,%d0
        rts
memend:

        resident cdname, 106, cdinit, cdend
cdname: .asciz  "amigappc.board"
expname: .asciz "expansion.library"
        .align  2
cdinit:
        movem.l %d1/%a0-%a1/%a5-%a6,-(%sp)
        move.l  4.w,%a6
        moveq   #0,%d0
        lea     expname(%pc),%a1
        jsr     OpenLibrary(%a6)
        tst.l   %d0
        beq.s   2f
        move.l  %d0,%a5
        exg     %a5,%a6
        jsr     AllocConfigDev(%a6)
        tst.l   %d0
        beq.s   1f
        move.l  %d0,%a0
        move.b  #0x02,14(%a0)                   /* cd_Flags: CDF_CONFIGME */
        move.b  #0xc2,16(%a0)                   /* er_Type: Zorro II, 128KB, no boot ROM */
        move.b  #110,17(%a0)                    /* er_Product */
        move.w  #8512,20(%a0)                   /* er_Manufacturer */
        move.l  #0x414d5043,22(%a0)             /* er_SerialNumber */
        move.l  #rom,32(%a0)                    /* cd_BoardAddr */
        move.l  #0x00020000,36(%a0)             /* cd_BoardSize */
        move.w  #0x00f0,40(%a0)                 /* cd_SlotAddr */
        move.w  #2,42(%a0)                      /* cd_SlotSize */
        jsr     AddConfigDev(%a6)
1:      move.l  %a6,%a1
        move.l  %a5,%a6
        jsr     CloseLibrary(%a6)
2:      movem.l (%sp)+,%d1/%a0-%a1/%a5-%a6
        moveq   #0,%d0
        rts
cdend:
