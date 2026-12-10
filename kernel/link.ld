/* falconOS kernel image layout.
 *
 * The UEFI loader allocates each PT_LOAD segment at its physical address,
 * so the image must live at a deterministic low address.  2 MiB is above
 * the firmware's real-mode/low-memory use and below the 4 GiB identity
 * mapped region.
 */

ENTRY(kernel_main)

SECTIONS
{
    . = 0x200000;

    .text : ALIGN(0x1000)
    {
        *(.text .text.*)
    }

    .rodata : ALIGN(0x1000)
    {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(0x1000)
    {
        *(.data .data.*)
    }

    .bss : ALIGN(0x1000)
    {
        *(COMMON)
        *(.bss .bss.*)
    }

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.llvm_addrsig)
    }
}
