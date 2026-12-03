/* ST7789 on a 16-bit 8080 bus. Data on GPIOB, RS/WR/RD on PC13..15,
   CS on PA15 (held low), reset on PA8, backlight on PC9 (low = on).
   The panel runs with INVON and wants each colour inverted with red and
   blue swapped, the combination the breakout and Atlan4 projects found
   working on real units. */
#include "board.h"
#include "lcd.h"

#define WR_BIT (1u << PIN_LCD_WR)
#define RS_BIT (1u << PIN_LCD_RS)
#define RD_BIT (1u << PIN_LCD_RD)

#define MADCTL_LANDSCAPE 0x68u      /* MX | MV | BGR */

static int ready;

static inline uint16_t panel_color(uint16_t c)
{
    c = (uint16_t)~c;
    return (uint16_t)((c & 0x1Fu) << 11 | (c & 0x07E0u) | c >> 11);
}

static inline void strobe(void)
{
    GPIOC->BRR = WR_BIT;
    __asm volatile("nop");
    GPIOC->BSRR = WR_BIT;
}

static void bus_write(uint16_t v)
{
    GPIOB->ODR = v;
    strobe();
}

static void cmd(uint8_t c)
{
    GPIOC->BRR = RS_BIT;
    bus_write(c);
    GPIOC->BSRR = RS_BIT;
}

static void cmd_args(uint8_t c, const uint8_t *a, unsigned n)
{
    cmd(c);
    while (n--)
        bus_write(*a++);
}

static void set_window(int x0, int y0, int x1, int y1)
{
    const uint8_t ca[4] = { x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF };
    const uint8_t ra[4] = { y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF };
    cmd_args(0x2A, ca, 4);
    cmd_args(0x2B, ra, 4);
}

static void window(int x0, int y0, int x1, int y1)
{
    set_window(x0, y0, x1, y1);
    cmd(0x2C);
}

/* Reads row y back as the RGB565 colours that were drawn. The panel sends
   three bytes a pixel, R G B with 6 bits each at the top, packed into
   16-bit bus words after one dummy word, and holds what panel_color wrote. */
void lcd_read_row(int y, uint16_t *out)
{
    set_window(0, y, LCD_W - 1, y);
    cmd(0x2E);
    GPIOB->CRL = 0x44444444u;
    GPIOB->CRH = 0x44444444u;
    uint8_t b[3];
    unsigned have = 0, x = 0;
    for (unsigned w = 0; x < LCD_W; w++) {
        GPIOC->BRR = RD_BIT;
        for (volatile int i = 0; i < 8; i++) { }   /* RD low 355 ns for frame memory */
        uint16_t v = (uint16_t)GPIOB->IDR;
        GPIOC->BSRR = RD_BIT;
        if (w == 0)
            continue;
        b[have++] = (uint8_t)(v >> 8);
        for (int k = 0; k < 2; k++) {
            if (have == 3) {
                uint16_t p = (uint16_t)((b[0] >> 3) << 11 | (b[1] >> 2) << 5 | b[2] >> 3);
                /* panel_color is its own inverse. */
                out[x++] = panel_color(p);
                have = 0;
                if (x == LCD_W)
                    break;
            }
            if (k == 0)
                b[have++] = (uint8_t)v;
        }
    }
    GPIOB->CRL = 0x33333333u;
    GPIOB->CRH = 0x33333333u;
}

void lcd_backlight(int on)
{
    if (on)
        gpio_clr(GPIOC, PIN_LCD_BL);
    else
        gpio_set(GPIOC, PIN_LCD_BL);
}

/* Takes over the bus without resetting the panel, which the bootloader has
   already initialised, so lcd_fill works before lcd_init. */
void lcd_bus_init(void)
{
    RCC->APB2ENR |= RCC_APB2_AFIO | RCC_APB2_IOPA | RCC_APB2_IOPB | RCC_APB2_IOPC;
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_MASK) | AFIO_MAPR_SWJ_SWDONLY;
    GPIOB->CRL = 0x33333333u;
    GPIOB->CRH = 0x33333333u;
    gpio_mode(GPIOA, PIN_LCD_CS, GPIO_OUT_PP_50);
    gpio_mode(GPIOA, PIN_LCD_RST, GPIO_OUT_PP_50);
    gpio_mode(GPIOC, PIN_LCD_RS, GPIO_OUT_PP_50);
    gpio_mode(GPIOC, PIN_LCD_WR, GPIO_OUT_PP_50);
    gpio_mode(GPIOC, PIN_LCD_RD, GPIO_OUT_PP_50);
    GPIOC->BSRR = RS_BIT | WR_BIT | RD_BIT;
    gpio_set(GPIOA, PIN_LCD_RST);
    gpio_clr(GPIOA, PIN_LCD_CS);
}

void lcd_init(void)
{
    lcd_bus_init();
    lcd_backlight(0);
    gpio_mode(GPIOC, PIN_LCD_BL, GPIO_OUT_PP_50);

    /* Hardware reset pulse, timing as in the OEM firmware. */
    gpio_set(GPIOA, PIN_LCD_RST);
    delay_ms(10);
    gpio_clr(GPIOA, PIN_LCD_RST);
    delay_ms(20);
    gpio_set(GPIOA, PIN_LCD_RST);
    delay_ms(120);

    static const uint8_t colmod = 0x55, madctl = MADCTL_LANDSCAPE;
    cmd(0x11);                       /* SLPOUT */
    delay_ms(120);
    cmd_args(0x3A, &colmod, 1);      /* 16 bit per pixel */
    cmd_args(0x36, &madctl, 1);
    cmd(0x21);                       /* INVON */
    cmd(0x13);                       /* NORON */
    cmd(0x29);                       /* DISPON */
    delay_ms(10);

    ready = 1;
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    lcd_backlight(1);
}

int lcd_ready(void) { return ready; }

void lcd_fill(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0)
        return;
    window(x, y, x + w - 1, y + h - 1);
    GPIOB->ODR = panel_color(color);
    for (uint32_t n = (uint32_t)w * (uint32_t)h; n; n--)
        strobe();
}

/* Draws s at (x, y) with the 6x10 font, each pixel scale by scale, and
   returns the x after the text. */
int lcd_text_scaled(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg)
{
    const struct font *f = &font_6x10;
    for (; *s; s++, x += f->w * scale) {
        unsigned ch = (unsigned char)*s;
        if (ch < f->first || ch > f->last)
            ch = '?';
        const unsigned char *g = f->rows + (ch - f->first) * f->h;
        for (unsigned r = 0; r < f->h; r++)
            for (unsigned c = 0; c < f->w; c++)
                lcd_fill(x + (int)c * scale, y + (int)r * scale, scale, scale,
                         g[r] & (0x80u >> c) ? fg : bg);
    }
    return x;
}

/* Draws s at (x, y) with the 6x10 font and returns the x after the text. */
int lcd_text(int x, int y, const char *s, uint16_t fg, uint16_t bg)
{
    const struct font *f = &font_6x10;
    const uint16_t pf = panel_color(fg), pb = panel_color(bg);
    for (; *s; s++, x += f->w) {
        unsigned ch = (unsigned char)*s;
        if (ch < f->first || ch > f->last)
            ch = '?';
        const unsigned char *g = f->rows + (ch - f->first) * f->h;
        window(x, y, x + f->w - 1, y + f->h - 1);
        for (unsigned r = 0; r < f->h; r++)
            for (unsigned c = 0; c < f->w; c++)
                bus_write(g[r] & (0x80u >> c) ? pf : pb);
    }
    return x;
}
