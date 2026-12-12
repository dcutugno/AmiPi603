/* SPDX-License-Identifier: MPL-2.0 */
/* Uklad jak w binariach AmigaOS 4: statyczny ELF od 0x01000000 z zachowanymi relokacjami (--emit-relocs) */
ENTRY(_start)
SECTIONS
{
  . = 0x01000000 + SIZEOF_HEADERS;
  .text   : { *(.text .text.*) KEEP(*(.resident)) }
  .rodata : { *(.rodata .rodata.*) }
  . = ALIGN(0x10000);
  .data   : { *(.data .data.*) *(.sdata .sdata.*) }
  .bss    : { *(.sbss .sbss.*) *(.bss .bss.*) *(COMMON) }
  /DISCARD/ : { *(.eh_frame) *(.note*) *(.comment) *(.gnu.attributes) }
}
