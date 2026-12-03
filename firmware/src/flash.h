/* Erase and program for this firmware's data pages, the saved waveforms
   from FLASH_WAVES_LO and the settings from FLASH_SETTINGS_LO. Both refuse
   any address outside FLASH_WAVES_LO..FLASH_DATA_HI, so they cannot touch
   the bootloader, the application or the OEM settings page. */
#ifndef FLASH_H
#define FLASH_H

#include <stdint.h>

#define FLASH_WAVES_LO    0x0800E400u
#define FLASH_SETTINGS_LO 0x0800F400u
#define FLASH_DATA_HI     0x0800FC00u
#define FLASH_PAGE        1024u

/* Both return 0 on success and -1 on a refused address, a controller error
   or a readback mismatch. flash_write needs halfword alignment, an even
   length and an erased destination. */
int flash_erase_page(uint32_t addr);
int flash_write(uint32_t addr, const void *src, unsigned bytes);

/* CRC-16/CCITT-FALSE, the check on stored records. */
uint16_t crc16(const uint8_t *p, unsigned n);

#endif
