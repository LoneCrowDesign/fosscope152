/* Vector table and reset entry for an image linked at 0x08003C00. */
#include <stdint.h>
#include "regs.h"

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);
void systick_handler(void);
void usb_lp_handler(void);
void fault_report(const uint32_t *frame, uint32_t exc_return);

void reset_handler(void);
void default_handler(void);
void hardfault_handler(void);

typedef void (*vector)(void);

__attribute__((section(".isr_vector"), used))
const vector vectors[16 + 60] = {
    [0] = (vector)&_estack,
    [1] = reset_handler,
    [2] = default_handler,          /* NMI */
    [3] = hardfault_handler,
    [4] = hardfault_handler,        /* MemManage */
    [5] = hardfault_handler,        /* BusFault */
    [6] = hardfault_handler,        /* UsageFault */
    [11] = default_handler,         /* SVCall */
    [12] = default_handler,         /* DebugMon */
    [14] = default_handler,         /* PendSV */
    [15] = systick_handler,
    [16 ... 35] = default_handler,
    [16 + USB_IRQ_LP] = usb_lp_handler,
    [37 ... 75] = default_handler,
};

/* Keep interrupts masked until the copy and clear finish, because the
   bootloader may have left sources pending. */
__attribute__((noreturn)) void reset_handler(void)
{
    __asm volatile("cpsid i");
    __asm volatile("msr basepri, %0\n cpsie f" :: "r"(0u));
    SCB_VTOR = (uint32_t)vectors;

    uint32_t *src = &_sidata, *dst = &_sdata;
    while (dst < &_edata)
        *dst++ = *src++;
    for (dst = &_sbss; dst < &_ebss; dst++)
        *dst = 0;

    main();
    for (;;) { }
}

void default_handler(void)
{
    fault_report(0, 0);
}

__attribute__((naked)) void hardfault_handler(void)
{
    __asm volatile(
        "tst lr, #4      \n"
        "ite eq          \n"
        "mrseq r0, msp   \n"
        "mrsne r0, psp   \n"
        "mov r1, lr      \n"
        "b fault_report  \n");
}

/* gcc may lower struct copies and loops to these even with -ffreestanding. */
void *memcpy(void *d, const void *s, unsigned n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    while (n--)
        *a++ = *b++;
    return d;
}

void *memset(void *d, int v, unsigned n)
{
    uint8_t *a = d;
    while (n--)
        *a++ = (uint8_t)v;
    return d;
}
