/* USB CDC ACM serial port, serviced from the USB low-priority interrupt. */
#ifndef USB_H
#define USB_H

#include <stdint.h>

struct usb_stats {
    uint32_t resets, setups, errors, tx_dropped;
    uint8_t configured, dtr;
};

void usb_init(void);                     /* needs the 48 MHz clock from HSE */
int  usb_ready(void);                    /* configured and the host holds DTR */
void usb_write(const void *data, unsigned n);
unsigned usb_tx_free(void);              /* bytes usb_write takes without waiting */
unsigned usb_read(void *buf, unsigned max);
/* Counts the host's DTR drops and bus resets, so a caller can tell that the
   port closed even when it reopened before the caller looked. */
uint32_t usb_session(void);
void usb_get_stats(struct usb_stats *s);

#endif
