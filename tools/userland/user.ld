OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

/* One flat EXEC image at the base of the PoternX user window. */
SECTIONS
{
    . = 0x2000000;
    .text : ALIGN(16)
    {
        *(.text .text.*)
    }
    .rodata : ALIGN(16)
    {
        *(.rodata .rodata.*)
    }
    . = ALIGN(4096);

    /DISCARD/ :
    {
        *(.note*)
        *(.comment)
        *(.eh_frame*)
    }
}
