ENTRY(entry)
SECTIONS { . = 0x10000; .text : { *(.start) *(.text*) *(.rodata*) } .data : { *(.data*) } .bss : { *(.bss*) *(COMMON) } /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment*) } }
