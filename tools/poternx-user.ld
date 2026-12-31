OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

/* Static ET_EXEC image placed at the base of the PoternX user window
 * (0x2000000 .. 0x2200000).  Used by PXAC and by pxal's own guest build. */
SECTIONS
{
    . = 0x2000000;

    .text : ALIGN(4096)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
    }

    .rodata : ALIGN(4096)
    {
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
    }

    .eh_frame : ALIGN(8)
    {
        *(.eh_frame .eh_frame.*)
    }

    /* crti.o pushes %rax in .init/.fini and crtn.o pops %rax and returns.
     * Both halves must land in one output section or _init/_fini fall
     * through into unmapped memory when musl runs exit handlers. */
    .init : ALIGN(8)
    {
        KEEP (*(SORT_NONE(.init)))
    }
    .fini : ALIGN(8)
    {
        KEEP (*(SORT_NONE(.fini)))
    }

    .preinit_array : ALIGN(8)
    {
        KEEP(*(.preinit_array .preinit_array.*))
    }
    .init_array : ALIGN(8)
    {
        KEEP(*(.init_array .init_array.*))
    }
    .fini_array : ALIGN(8)
    {
        KEEP(*(.fini_array .fini_array.*))
    }

    .tdata : ALIGN(8)
    {
        *(.tdata .tdata.*)
    }
    .tbss : ALIGN(8)
    {
        *(.tbss .tbss.*)
    }

    . = ALIGN(4096);
    .data : ALIGN(4096)
    {
        *(.data .data.*)
        *(.sdata .sdata.*)
    }

    .bss : ALIGN(4096)
    {
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        __bss_end = .;
    }

    /DISCARD/ :
    {
        *(.note*)
        *(.comment)
    }
}
