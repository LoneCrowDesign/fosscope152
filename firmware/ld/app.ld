/* Application image for the stock DSO BOOT bootloader.
   0x08000000..0x08003BFF holds the stock bootloader and must never be written.
   0x0800E400..0x0800F3FF holds saved waveforms, see wave.c. The bootloader
   erases only the pages an image covers, so they survive an update.
   0x0800F400..0x0800FBFF is reserved for this firmware's settings, see settings.c.
   0x0800FC00..0x0800FFFF holds the OEM settings and calibration page. */

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08003C00, LENGTH = 0xA800
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 20K
}

ENTRY(reset_handler)

SECTIONS
{
    .isr_vector : {
        KEEP(*(.isr_vector))
    } > FLASH

    .text : {
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > FLASH

    .ARM.exidx : { *(.ARM.exidx*) } > FLASH

    _sidata = LOADADDR(.data);
    .data : {
        _sdata = .;
        *(.data .data.*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

    .bss (NOLOAD) : {
        _sbss = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    _estack = ORIGIN(RAM) + LENGTH(RAM);
    _image_end = LOADADDR(.data) + SIZEOF(.data);

    /DISCARD/ : { *(.comment) *(.ARM.attributes) }
}
