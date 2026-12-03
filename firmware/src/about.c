/* About screen. The logo, name and version, live readings of the clock,
   supplies and ADC, and the stored zero table. */
#include "about.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "lcd.h"
#include "logo.h"
#include "settings.h"
#include "version.h"

#define READ_Y    70
#define READ_H    12
#define VALUE_X   82
#define TABLE_Y   164
#define REFRESH_MS 200u

static const char *const range_short[SET_RANGES] = {
    "10m", "20m", "50m", ".1", ".2", ".5", "1", "2", "5", "10", "20",
};

static void value(int row, const char *s)
{
    int y = READ_Y + row * READ_H;
    int end = lcd_text(VALUE_X, y, s, C_WHITE, C_BLACK);
    lcd_fill(end, y, LCD_W - end, 10, C_BLACK);
}

/* The zero as an offset from nominal, or -- if unmeasured. */
static void draw_cell(unsigned dc, unsigned r, unsigned counts)
{
    char cell[8], *p = cell;
    if (counts) {
        int32_t d = (int32_t)counts - SET_ZERO_NOMINAL;
        if (d > 0) *p++ = '+';
        p = fmt_i(p, d);
    } else {
        p = fmt_s(p, "--");
    }
    fmt_pad(p, cell, 4);
    lcd_text(28 + (int)r * 26, TABLE_Y + 14 + (dc ? 0 : 12), cell, C_WHITE, C_BLACK);
}

void about_enter(void)
{
    /* The channel check reads PA0, the generator pin, driven low. */
    gen_set(0, 0);
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);

    logo_draw(&logo_small, 6, 4, C_WHITE);
    lcd_text_scaled(74, 8, "Fosscope", 2, C_WHITE, C_BLACK);
    lcd_text(74, 32, "Version " FW_VERSION, C_WHITE, C_BLACK);
    lcd_text(74, 44, "(c) Lone Crow Design", C_GREY, C_BLACK);

    static const char *const names[] = {
        "Clock", "Uptime", "VDDA", "Battery", "Input raw", "ADC check",
    };
    for (int i = 0; i < 6; i++)
        lcd_text(4, READ_Y + i * READ_H, names[i], C_GREY, C_BLACK);

    char buf[40];
    fmt_s(fmt_u(buf, g_sysclk_hz / 1000000u),
          g_clock_from_hse ? " MHz from HSE" : " MHz on HSI, HSE failed");
    value(0, buf);

    lcd_text(4, TABLE_Y - 14, "Zero, counts from nominal, by V/div", C_GREY, C_BLACK);
    for (unsigned r = 0; r < SET_RANGES; r++)
        lcd_text(28 + (int)r * 26, TABLE_Y, range_short[r], C_GREY, C_BLACK);
    lcd_text(4, TABLE_Y + 14, "DC", C_GREY, C_BLACK);
    lcd_text(4, TABLE_Y + 26, "AC", C_GREY, C_BLACK);
    for (unsigned dc = 0; dc < 2; dc++)
        for (unsigned r = 0; r < SET_RANGES; r++)
            draw_cell(dc, r, g_settings.zero[dc][r]);
    lcd_text(4, LCD_H - 14, "Zero calibration runs from the settings page", C_GREY, C_BLACK);
    about_update();
}

void about_update(void)
{
    static uint32_t next_ms;
    if ((int32_t)(g_ms - next_ms) < 0)
        return;
    next_ms = g_ms + REFRESH_MS;

    char buf[48], *p;
    /* Battery first, so a stale result cannot come from VREFINT. */
    uint32_t vbat_raw = adc_read_avg(ADC_CH_VBAT, 16);
    uint32_t vdda_mv = adc_vdda_mv();
    uint32_t vbat_mv = vbat_raw * vdda_mv * 2u / 4095u;

    fmt_s(fmt_milli(buf, g_ms, 1), " s");
    value(1, buf);
    fmt_s(fmt_milli(buf, vdda_mv, 2), " V");
    value(2, buf);
    p = fmt_s(fmt_milli(buf, vbat_mv, 2), " V, raw ");
    fmt_u(p, vbat_raw);
    value(3, buf);
    fmt_u(buf, adc_read_avg(ADC_CH_INPUT, 16));
    value(4, buf);

    /* Channel 0 reads PA0 at about 0 with the generator stopped. Channel 2
       reads PA2, the attenuator relay drive, at about 4095 from 500 mV/div
       up and about 0 below. VREFINT on 17 reads about 1485. */
    static const unsigned ch[] = { 0, 2, ADC_CH_VBAT, 17 };
    p = buf;
    for (unsigned i = 0; i < 4; i++) {
        p = fmt_s(p, i ? "  " : "");
        p = fmt_s(fmt_u(p, ch[i]), ":");
        p = fmt_u(p, adc_read_avg(ch[i], 8));
    }
    value(5, buf);
}
