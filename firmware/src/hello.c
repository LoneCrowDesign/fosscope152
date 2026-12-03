/* Hardware bring-up screen. It proves that the power hold, LCD, buttons and
   ADC work, and shows the panel's colour order and orientation. It is out
   of the MODE cycle, so the linker drops it. To bring it back, add a
   screen in main.c that calls hello_enter and hello_update. */
#include "hello.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "lcd.h"
#include "usb.h"
#include "version.h"

#define VERSION "hello v" FW_VERSION

static void field(int x, int y, const char *s, int width)
{
    int end = lcd_text(x, y, s, C_WHITE, C_BLACK);
    lcd_fill(end, y, x + width * 6 - end, 10, C_BLACK);
}

static const char *const btn_name[BTN_COUNT] = {
    "UP", "DOWN", "LEFT", "RIGHT", "OK", "MODE", "AUTO", "RUN", "POWER",
};

static void draw_static(void)
{
    lcd_text(4, 4, "TOP-LEFT", C_YELLOW, C_BLACK);
    lcd_text(LCD_W - 4 - 9 * 6, LCD_H - 14, "BOT-RIGHT", C_YELLOW, C_BLACK);
    lcd_text(100, 4, "fosscope152 " VERSION, C_CYAN, C_BLACK);

    lcd_text(4, 24, "Clock", C_GREY, C_BLACK);
    lcd_text(4, 38, "Uptime s", C_GREY, C_BLACK);
    lcd_text(4, 52, "VDDA V", C_GREY, C_BLACK);
    lcd_text(4, 66, "Battery V", C_GREY, C_BLACK);
    lcd_text(4, 80, "Input raw", C_GREY, C_BLACK);
    lcd_text(4, 104, "Buttons (green = pressed)", C_GREY, C_BLACK);

    static const struct { uint16_t c; const char *n; } bar[] = {
        { C_RED, "RED" }, { C_GREEN, "GREEN" }, { C_BLUE, "BLUE" }, { C_WHITE, "WHITE" },
    };
    for (int i = 0; i < 4; i++) {
        int x = 4 + i * 78;
        lcd_fill(x, 170, 74, 36, bar[i].c);
        lcd_text(x + 2, 208, bar[i].n, C_WHITE, C_BLACK);
    }
    lcd_text(4, LCD_H - 14, "Hold POWER 1 s to switch off", C_GREY, C_BLACK);
    lcd_text(180, LCD_H - 14, "MODE next screen", C_GREY, C_BLACK);
}

static void draw_buttons(uint32_t pressed)
{
    for (int i = 0; i < BTN_COUNT; i++) {
        int x = 4 + (i % 5) * 62, y = 120 + (i / 5) * 18;
        int on = (pressed >> i) & 1;
        lcd_fill(x, y - 2, 58, 14, on ? C_GREEN : C_GREY);
        lcd_text(x + 4, y, btn_name[i], C_BLACK, on ? C_GREEN : C_GREY);
    }
}

static uint32_t hello_buttons;

void hello_enter(void)
{
    char buf[40], *p;
    gen_set(0, 0);
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    draw_static();
    p = fmt_u(buf, g_sysclk_hz / 1000000u);
    fmt_s(p, g_clock_from_hse ? " MHz from HSE" : " MHz on HSI, HSE failed");
    field(70, 24, buf, 40);
    hello_buttons = 0;
    draw_buttons(0);
}

void hello_update(uint32_t b)
{
    char buf[64], *p;
    if (b != hello_buttons) {
        draw_buttons(b);
        hello_buttons = b;
    }

    static uint32_t next_ms;
    if ((int32_t)(g_ms - next_ms) < 0)
        return;
    next_ms = g_ms + 200u;

    /* Battery first, so a stale result cannot come from VREFINT. */
    uint32_t vbat_raw = adc_read_avg(ADC_CH_VBAT, 16);
    uint32_t vdda_mv = adc_vdda_mv();
    uint32_t vbat_mv = vbat_raw * vdda_mv * 2u / 4095u;
    uint32_t in_raw = adc_read_avg(ADC_CH_INPUT, 16);

    fmt_milli(buf, g_ms, 1);
    field(70, 38, buf, 12);
    fmt_milli(buf, vdda_mv, 2);
    field(70, 52, buf, 12);
    p = fmt_milli(buf, vbat_mv, 2);
    p = fmt_s(p, "  (raw ");
    p = fmt_u(p, vbat_raw);
    fmt_s(p, ")");
    field(70, 66, buf, 30);
    fmt_u(buf, in_raw);
    field(70, 80, buf, 12);

    /* Channel check against pins with known levels. PA0 is driven low and
       PA2 high, so expect about 0 and 4095, and about 1485 for VREFINT. */
    static const unsigned ch[] = { 0, 2, ADC_CH_VBAT, 17 };
    p = buf;
    for (unsigned i = 0; i < 4; i++) {
        p = fmt_s(p, i ? " " : "ch0/2/7/17 ");
        p = fmt_u(p, adc_read_avg(ch[i], 8));
    }
    field(4, 90, buf, 40);

    if (!g_clock_from_hse) {
        field(4, 156, "USB off, needs the HSE clock", 52);
        return;
    }
    struct usb_stats u;
    usb_get_stats(&u);
    p = fmt_s(buf, "USB cfg ");
    p = fmt_u(p, u.configured);
    p = fmt_s(p, " dtr ");
    p = fmt_u(p, u.dtr);
    p = fmt_s(p, " resets ");
    p = fmt_u(p, u.resets);
    p = fmt_s(p, " setups ");
    p = fmt_u(p, u.setups);
    p = fmt_s(p, " err ");
    fmt_u(p, u.errors);
    field(4, 156, buf, 52);
}

