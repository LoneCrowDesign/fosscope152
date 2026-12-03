#include "flash.h"
#include "regs.h"

static int allowed(uint32_t addr, unsigned bytes)
{
    return addr >= FLASH_WAVES_LO && addr < FLASH_DATA_HI && bytes <= FLASH_DATA_HI - addr;
}

uint16_t crc16(const uint8_t *p, unsigned n)
{
    uint16_t c = 0xFFFFu;
    while (n--) {
        c ^= (uint16_t)(*p++ << 8);
        for (unsigned b = 0; b < 8; b++)
            c = (uint16_t)(c & 0x8000u ? (unsigned)(c << 1) ^ 0x1021u : (unsigned)(c << 1));
    }
    return c;
}

static void unlock(void)
{
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = FLASH_KEY1;
        FLASH->KEYR = FLASH_KEY2;
    }
    while (FLASH->SR & FLASH_SR_BSY) { }
    FLASH->SR = FLASH_SR_EOP | FLASH_SR_PGERR | FLASH_SR_WRPRTERR;
}

static int finish(uint32_t mode)
{
    while (FLASH->SR & FLASH_SR_BSY) { }
    int bad = (FLASH->SR & (FLASH_SR_PGERR | FLASH_SR_WRPRTERR)) != 0;
    FLASH->CR &= ~mode;
    return bad;
}

int flash_erase_page(uint32_t addr)
{
    if ((addr & (FLASH_PAGE - 1u)) || !allowed(addr, FLASH_PAGE))
        return -1;
    unlock();
    FLASH->CR |= FLASH_CR_PER;
    FLASH->AR = addr;
    FLASH->CR |= FLASH_CR_STRT;
    int bad = finish(FLASH_CR_PER);
    FLASH->CR |= FLASH_CR_LOCK;
    for (unsigned i = 0; !bad && i < FLASH_PAGE; i += 4)
        bad = *(volatile uint32_t *)(addr + i) != 0xFFFFFFFFu;
    return bad ? -1 : 0;
}

int flash_write(uint32_t addr, const void *src, unsigned bytes)
{
    if ((addr & 1u) || (bytes & 1u) || !allowed(addr, bytes))
        return -1;
    const uint16_t *s = src;
    int bad = 0;
    unlock();
    for (unsigned i = 0; !bad && i < bytes / 2u; i++) {
        FLASH->CR |= FLASH_CR_PG;
        *(volatile uint16_t *)(addr + 2u * i) = s[i];
        bad = finish(FLASH_CR_PG);
    }
    FLASH->CR |= FLASH_CR_LOCK;
    for (unsigned i = 0; !bad && i < bytes / 2u; i++)
        bad = *(volatile uint16_t *)(addr + 2u * i) != s[i];
    return bad ? -1 : 0;
}
