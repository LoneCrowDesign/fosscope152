/* USB CDC ACM device on the STM32F103-compatible USBD block. It runs in the
   USB low-priority interrupt so a slow command in the main loop cannot
   stall the host.

   Endpoints are 0 control, 1 bulk data in both directions and 2 the CDC
   notification IN, which never sends. */
#include "usb.h"
#include "board.h"

#define USB_VID 0x1209u   /* pid.codes */
#define USB_PID 0x0001u   /* pid.codes test PID, private use only */

#define PMA_EP0_TX 64u
#define PMA_EP0_RX 128u
#define PMA_EP1_TX 192u
#define PMA_EP1_RX 256u
#define PMA_EP2_TX 320u
#define BT_ADDR_TX(n)  (8u * (n))
#define BT_COUNT_TX(n) (8u * (n) + 2u)
#define BT_ADDR_RX(n)  (8u * (n) + 4u)
#define BT_COUNT_RX(n) (8u * (n) + 6u)
#define BT_RX_64       0x8400u   /* 32-byte blocks, one block */
#define PKT 64u

#define EPR_CTR_RX   0x8000u
#define EPR_DTOG_RX  0x4000u
#define EPR_STAT_RX  0x3000u
#define EPR_SETUP    0x0800u
#define EPR_KEEP     0x0F0Fu    /* type, kind and address, plain read-write */
#define EPR_CTR_TX   0x0080u
#define EPR_DTOG_TX  0x0040u
#define EPR_STAT_TX  0x0030u
#define TX_STALL 0x0010u
#define TX_NAK   0x0020u
#define TX_VALID 0x0030u
#define RX_STALL 0x1000u
#define RX_VALID 0x3000u
#define EP_CONTROL   0x0200u
#define EP_INTERRUPT 0x0600u

#define CNTR_FRES   (1u << 0)
#define CNTR_RESETM (1u << 10)
#define CNTR_CTRM   (1u << 15)
#define ISTR_CTR    (1u << 15)
#define ISTR_ERR    (1u << 13)
#define ISTR_RESET  (1u << 10)
#define ISTR_OTHER  0x5B00u     /* PMAOVR, WKUP, SUSP, SOF, ESOF */

#define PIN_USB_DM 11
#define PIN_USB_DP 12

#define TX_SIZE 1024u           /* powers of two */
#define RX_SIZE 256u
#define TX_STALL_MS 100u

static const uint8_t dev_desc[18] = {
    18, 1, 0x00, 0x02, 0x02, 0, 0, PKT,
    USB_VID & 0xFF, USB_VID >> 8, USB_PID & 0xFF, USB_PID >> 8,
    0x00, 0x01, 1, 2, 3, 1,
};

static const uint8_t cfg_desc[67] = {
    9, 2, 67, 0, 2, 1, 0, 0x80, 50,
    9, 4, 0, 0, 1, 0x02, 0x02, 0x00, 0,       /* CDC ACM, no AT protocol, so ModemManager leaves it alone */
    5, 0x24, 0x00, 0x10, 0x01,                 /* header */
    5, 0x24, 0x01, 0x00, 1,                    /* call management */
    4, 0x24, 0x02, 0x02,                       /* line coding and control line state */
    5, 0x24, 0x06, 0, 1,                       /* union */
    7, 5, 0x82, 3, 8, 0, 255,
    9, 4, 1, 0, 2, 0x0A, 0, 0, 0,
    7, 5, 0x01, 2, PKT, 0, 0,
    7, 5, 0x81, 2, PKT, 0, 0,
};

static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };   /* 115200 8N1, ignored */

static struct usb_stats stats;
static volatile uint32_t session;

static const uint8_t *ep0_ptr;
static uint16_t ep0_left;
static uint8_t ep0_zlp, ep0_last_full, ep0_out_pending, addr_pending, new_addr;
static uint8_t ep0_buf[64];

static uint8_t tx_ring[TX_SIZE];
static volatile uint16_t tx_head, tx_tail;
static uint8_t tx_busy, tx_last_full;

static uint8_t rx_ring[RX_SIZE];
static volatile uint16_t rx_head, rx_tail;
static volatile uint8_t rx_held;          /* EP1 OUT packet left in PMA, ring full */

static void irq_off(void) { NVIC_ICER(0) = 1u << USB_IRQ_LP; }
static void irq_on(void)  { NVIC_ISER(0) = 1u << USB_IRQ_LP; }

static void pma_write(uint32_t off, const uint8_t *d, unsigned n)
{
    for (unsigned i = 0; i < n; i += 2) {
        uint16_t w = d[i];
        if (i + 1 < n)
            w |= (uint16_t)(d[i + 1] << 8);
        USB_PMA(off + i) = w;
    }
}

static void pma_read(uint32_t off, uint8_t *d, unsigned n)
{
    for (unsigned i = 0; i < n; i += 2) {
        uint16_t w = USB_PMA(off + i);
        d[i] = (uint8_t)w;
        if (i + 1 < n)
            d[i + 1] = (uint8_t)(w >> 8);
    }
}

/* STAT and DTOG bits toggle when written with 1, and CTR bits clear when
   written with 0, so every write keeps CTR at 1 and toggles only the bits
   that must change. */
static void set_tx(unsigned ep, uint32_t stat)
{
    uint32_t v = USB_EPR(ep);
    USB_EPR(ep) = (v & EPR_KEEP) | EPR_CTR_RX | EPR_CTR_TX | ((v ^ stat) & EPR_STAT_TX);
}

static void set_rx(unsigned ep, uint32_t stat)
{
    uint32_t v = USB_EPR(ep);
    USB_EPR(ep) = (v & EPR_KEEP) | EPR_CTR_RX | EPR_CTR_TX | ((v ^ stat) & EPR_STAT_RX);
}

static void clear_ctr_rx(unsigned ep) { USB_EPR(ep) = (USB_EPR(ep) & EPR_KEEP) | EPR_CTR_TX; }
static void clear_ctr_tx(unsigned ep) { USB_EPR(ep) = (USB_EPR(ep) & EPR_KEEP) | EPR_CTR_RX; }

static void clear_dtog(unsigned ep)
{
    uint32_t v = USB_EPR(ep);
    USB_EPR(ep) = (v & (EPR_KEEP | EPR_DTOG_RX | EPR_DTOG_TX)) | EPR_CTR_RX | EPR_CTR_TX;
}

/* Runs in the interrupt, or in the main loop with the interrupt masked. */
static void tx_pump(void)
{
    if (tx_busy)
        return;
    unsigned n = (uint16_t)(tx_head - tx_tail);
    if (n == 0 && !tx_last_full)
        return;
    if (n > PKT)
        n = PKT;
    uint8_t pkt[PKT];
    for (unsigned i = 0; i < n; i++)
        pkt[i] = tx_ring[(tx_tail + i) & (TX_SIZE - 1)];
    tx_tail = (uint16_t)(tx_tail + n);
    pma_write(PMA_EP1_TX, pkt, n);
    USB_PMA(BT_COUNT_TX(1)) = (uint16_t)n;
    tx_last_full = n == PKT;        /* a full packet with nothing after it needs a ZLP */
    tx_busy = 1;
    set_tx(1, TX_VALID);
}

static void rx_take(unsigned n)
{
    uint8_t pkt[PKT];
    pma_read(PMA_EP1_RX, pkt, n);
    for (unsigned i = 0; i < n; i++)
        rx_ring[(rx_head + i) & (RX_SIZE - 1)] = pkt[i];
    rx_head = (uint16_t)(rx_head + n);
}

static unsigned rx_count(void) { return (USB_PMA(BT_COUNT_RX(1)) & 0x3FFu) > PKT ? PKT : USB_PMA(BT_COUNT_RX(1)) & 0x3FFu; }

static void reset_endpoints(void)
{
    USB_BTABLE = 0;
    USB_PMA(BT_ADDR_TX(0)) = PMA_EP0_TX; USB_PMA(BT_COUNT_TX(0)) = 0;
    USB_PMA(BT_ADDR_RX(0)) = PMA_EP0_RX; USB_PMA(BT_COUNT_RX(0)) = BT_RX_64;
    USB_PMA(BT_ADDR_TX(1)) = PMA_EP1_TX; USB_PMA(BT_COUNT_TX(1)) = 0;
    USB_PMA(BT_ADDR_RX(1)) = PMA_EP1_RX; USB_PMA(BT_COUNT_RX(1)) = BT_RX_64;
    USB_PMA(BT_ADDR_TX(2)) = PMA_EP2_TX; USB_PMA(BT_COUNT_TX(2)) = 0;
    USB_PMA(BT_ADDR_RX(2)) = 0;          USB_PMA(BT_COUNT_RX(2)) = 0;

    USB_EPR(0) = EP_CONTROL | 0u;
    set_rx(0, RX_VALID);
    set_tx(0, TX_NAK);
    USB_EPR(1) = 1u;
    set_rx(1, RX_VALID);
    set_tx(1, TX_NAK);
    USB_EPR(2) = EP_INTERRUPT | 2u;
    set_tx(2, TX_NAK);
    USB_DADDR = 0x80u;

    stats.configured = 0;
    stats.dtr = 0;
    stats.resets++;
    session++;
    addr_pending = ep0_out_pending = 0;
    tx_busy = tx_last_full = 0;
    tx_tail = tx_head;
    rx_held = 0;
}

static void ep0_chunk(void)
{
    unsigned n = ep0_left > PKT ? PKT : ep0_left;
    pma_write(PMA_EP0_TX, ep0_ptr, n);
    USB_PMA(BT_COUNT_TX(0)) = (uint16_t)n;
    ep0_ptr += n;
    ep0_left = (uint16_t)(ep0_left - n);
    ep0_last_full = n == PKT;
    set_tx(0, TX_VALID);
}

static void ep0_in(const uint8_t *p, unsigned len, unsigned wlength)
{
    if (len > wlength)
        len = wlength;
    ep0_zlp = len < wlength && len % PKT == 0;
    ep0_ptr = p;
    ep0_left = (uint16_t)len;
    ep0_chunk();
    set_rx(0, RX_VALID);
}

static void ep0_ack(void)
{
    ep0_left = 0;
    ep0_zlp = 0;
    USB_PMA(BT_COUNT_TX(0)) = 0;
    set_tx(0, TX_VALID);
}

static void ep0_stall(void)
{
    set_tx(0, TX_STALL);
    set_rx(0, RX_STALL);
}

static void send_string(unsigned idx, unsigned wlength)
{
    char serial[9];
    const char *s;
    if (idx == 0) {
        static const uint8_t langs[4] = { 4, 3, 0x09, 0x04 };
        ep0_in(langs, 4, wlength);
        return;
    }
    if (idx == 1) {
        s = "fosscope152";
    } else if (idx == 2) {
        s = "DSO-152 fosscope";
    } else if (idx == 3) {
        const uint32_t *uid = (const uint32_t *)0x1FFFF7E8u;
        uint32_t v = uid[0] ^ uid[1] ^ uid[2];
        for (int i = 0; i < 8; i++)
            serial[i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 0xFu];
        serial[8] = 0;
        s = serial;
    } else {
        ep0_stall();
        return;
    }
    unsigned n = 0;
    while (s[n] && n < 31) {
        ep0_buf[2 + 2 * n] = (uint8_t)s[n];
        ep0_buf[3 + 2 * n] = 0;
        n++;
    }
    ep0_buf[0] = (uint8_t)(2 + 2 * n);
    ep0_buf[1] = 3;
    ep0_in(ep0_buf, ep0_buf[0], wlength);
}

static void setup(const uint8_t *s)
{
    uint8_t type = s[0], req = s[1];
    unsigned value = s[2] | s[3] << 8, index = s[4] | s[5] << 8, length = s[6] | s[7] << 8;
    stats.setups++;

    if ((type & 0x60) == 0x20) {                       /* CDC class requests */
        switch (req) {
        case 0x20:                                     /* SET_LINE_CODING, 7 bytes follow */
            ep0_out_pending = 1;
            set_rx(0, RX_VALID);
            return;
        case 0x21:
            ep0_in(line_coding, sizeof line_coding, length);
            return;
        case 0x22:                                     /* SET_CONTROL_LINE_STATE */
            if (stats.dtr && !(value & 1u))
                session++;
            stats.dtr = value & 1u;
            if (!stats.dtr)
                tx_tail = tx_head;
            ep0_ack();
            return;
        case 0x23:                                     /* SEND_BREAK */
            ep0_ack();
            return;
        }
        ep0_stall();
        return;
    }
    if (type & 0x60) {
        ep0_stall();
        return;
    }

    switch (req) {
    case 0:                                            /* GET_STATUS */
        ep0_buf[0] = ep0_buf[1] = 0;
        ep0_in(ep0_buf, 2, length);
        break;
    case 1:                                            /* CLEAR_FEATURE */
        if (type == 2 && value == 0) {                 /* endpoint halt */
            unsigned ep = index & 0x0Fu;
            if (ep == 1 || ep == 2) {
                clear_dtog(ep);
                if (index & 0x80u) {
                    set_tx(ep, TX_NAK);
                    if (ep == 1)
                        tx_busy = 0;
                } else {
                    set_rx(ep, RX_VALID);
                }
            }
        }
        ep0_ack();
        break;
    case 3:                                            /* SET_FEATURE */
        ep0_ack();
        break;
    case 5:                                            /* SET_ADDRESS, applied after the status stage */
        new_addr = (uint8_t)(value & 0x7Fu);
        addr_pending = 1;
        ep0_ack();
        break;
    case 6:                                            /* GET_DESCRIPTOR */
        switch (value >> 8) {
        case 1: ep0_in(dev_desc, sizeof dev_desc, length); break;
        case 2: ep0_in(cfg_desc, sizeof cfg_desc, length); break;
        case 3: send_string(value & 0xFFu, length); break;
        default: ep0_stall(); break;
        }
        break;
    case 8:                                            /* GET_CONFIGURATION */
        ep0_buf[0] = stats.configured;
        ep0_in(ep0_buf, 1, length);
        break;
    case 9:                                            /* SET_CONFIGURATION */
        stats.configured = (uint8_t)value;
        clear_dtog(1);
        clear_dtog(2);
        set_rx(1, RX_VALID);
        set_tx(1, TX_NAK);
        tx_busy = tx_last_full = 0;
        ep0_ack();
        break;
    case 10:                                           /* GET_INTERFACE */
        ep0_buf[0] = 0;
        ep0_in(ep0_buf, 1, length);
        break;
    case 11:                                           /* SET_INTERFACE */
        ep0_ack();
        break;
    default:
        ep0_stall();
        break;
    }
}

void usb_lp_handler(void)
{
    uint32_t istr = USB_ISTR;
    if (istr & ISTR_RESET) {
        USB_ISTR = ~ISTR_RESET & 0xFFFFu;
        reset_endpoints();
    }
    if (istr & ISTR_ERR) {
        stats.errors++;
        USB_ISTR = ~ISTR_ERR & 0xFFFFu;
    }
    if (istr & ISTR_OTHER)
        USB_ISTR = ~(istr & ISTR_OTHER) & 0xFFFFu;

    while ((istr = USB_ISTR) & ISTR_CTR) {
        unsigned ep = istr & 0xFu;
        uint32_t e = USB_EPR(ep);

        if (e & EPR_CTR_TX) {
            clear_ctr_tx(ep);
            if (ep == 0) {
                if (addr_pending) {
                    USB_DADDR = 0x80u | new_addr;
                    addr_pending = 0;
                } else if (ep0_left || (ep0_zlp && ep0_last_full)) {
                    if (!ep0_left)
                        ep0_zlp = 0;
                    ep0_chunk();
                }
            } else if (ep == 1) {
                tx_busy = 0;
                tx_pump();
            }
        }

        if (e & EPR_CTR_RX) {
            if (ep == 0) {
                if (e & EPR_SETUP) {
                    uint8_t s[8];
                    pma_read(PMA_EP0_RX, s, 8);
                    clear_ctr_rx(0);
                    setup(s);
                } else if (ep0_out_pending) {
                    unsigned n = USB_PMA(BT_COUNT_RX(0)) & 0x3FFu;
                    pma_read(PMA_EP0_RX, line_coding, n < 7 ? n : 7);
                    clear_ctr_rx(0);
                    ep0_out_pending = 0;
                    ep0_ack();
                } else {
                    clear_ctr_rx(0);
                    set_rx(0, RX_VALID);
                }
            } else if (ep == 1) {
                unsigned n = rx_count();
                clear_ctr_rx(1);
                if (RX_SIZE - (uint16_t)(rx_head - rx_tail) >= n) {
                    rx_take(n);
                    set_rx(1, RX_VALID);
                } else {
                    rx_held = 1;               /* stays NAK until the main loop drains the ring */
                }
            } else {
                clear_ctr_rx(ep);
            }
        }
    }
}

void usb_init(void)
{
    RCC->APB2ENR |= RCC_APB2_IOPA;
    /* D+ has a fixed pull-up. Holding it low makes the host see a detach,
       so it enumerates afresh instead of talking to whatever ran before. */
    gpio_clr(GPIOA, PIN_USB_DP);
    gpio_mode(GPIOA, PIN_USB_DP, GPIO_OUT_PP_50);
    delay_ms(30);
    gpio_mode(GPIOA, PIN_USB_DP, GPIO_IN_FLOAT);
    gpio_mode(GPIOA, PIN_USB_DM, GPIO_IN_FLOAT);

    RCC->APB1ENR |= RCC_APB1_USB;
    USB_CNTR = CNTR_FRES;
    delay_ms(1);
    USB_CNTR = 0;
    USB_ISTR = 0;
    USB_BTABLE = 0;
    USB_DADDR = 0;
    USB_CNTR = CNTR_CTRM | CNTR_RESETM;
    NVIC_ICPR(0) = 1u << USB_IRQ_LP;
    irq_on();
}

int usb_ready(void)
{
    return stats.configured && stats.dtr;
}

void usb_write(const void *data, unsigned n)
{
    const uint8_t *p = data;
    uint32_t stalled_at = g_ms;
    while (n) {
        if (!usb_ready()) {
            stats.tx_dropped += n;
            return;
        }
        unsigned space = TX_SIZE - (uint16_t)(tx_head - tx_tail);
        if (space == 0) {
            if (g_ms - stalled_at > TX_STALL_MS) {
                stats.tx_dropped += n;
                return;
            }
            continue;
        }
        unsigned k = n < space ? n : space;
        for (unsigned i = 0; i < k; i++)
            tx_ring[(tx_head + i) & (TX_SIZE - 1)] = p[i];
        tx_head = (uint16_t)(tx_head + k);
        p += k;
        n -= k;
        stalled_at = g_ms;
        irq_off();
        tx_pump();
        irq_on();
    }
}

unsigned usb_tx_free(void)
{
    return TX_SIZE - (uint16_t)(tx_head - tx_tail);
}

uint32_t usb_session(void)
{
    return session;
}

unsigned usb_read(void *buf, unsigned max)
{
    uint8_t *p = buf;
    unsigned n = 0;
    while (n < max && rx_tail != rx_head) {
        p[n++] = rx_ring[rx_tail & (RX_SIZE - 1)];
        rx_tail = (uint16_t)(rx_tail + 1);
    }
    if (rx_held && RX_SIZE - (uint16_t)(rx_head - rx_tail) >= PKT) {
        irq_off();
        rx_take(rx_count());
        rx_held = 0;
        set_rx(1, RX_VALID);
        irq_on();
    }
    return n;
}

void usb_get_stats(struct usb_stats *s)
{
    *s = stats;
}
