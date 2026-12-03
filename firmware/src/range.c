/* Range gain bench. With a ×1 probe on the CAL terminal, PA0 steps between
   ground and VDD on every OEM range, and the ADC delta gives that range's
   scale. Where the step clips, the other ranges give the scale, since
   indices 4 and 9 differ only by the relay. Oversampling resolves the small
   steps of the least sensitive ranges below one count. */
#include "range.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "lcd.h"

#define SAMPLES      1024u
#define RELAY_SETTLE 150u   /* ms after a relay or mux change */
#define STEP_SETTLE  50u    /* ms after PA0 changes level */
#define AC_SETTLE    600u   /* 47 nF into the 1 MΩ input is about 47 ms */
#define PEAK_READS   64u
#define CLIP_HI      3780u  /* amplifier saturates near 3820 */

#define ROW_Y0   44
#define ROW_H    11
#define STATUS_Y 204
#define COLS     53

#define MUX_GROUND 6u

/* The OEM ranges, then relay-off tap 5 and channel 7 in both relay states,
   which the OEM never selects. */
static const struct { const char *label; uint8_t relay, mux; } bench_row[] = {
    { "10mV", 0, 0 }, { "20mV", 0, 1 }, { "50mV", 0, 2 }, { "100mV", 0, 3 },
    { "200mV", 0, 4 }, { "500mV", 1, 0 }, { "1V", 1, 1 }, { "2V", 1, 2 },
    { "5V", 1, 3 }, { "10V", 1, 4 }, { "20V", 1, 5 },
    { "tap5", 0, 5 }, { "mux7", 0, 7 }, { "mux7", 1, 7 },
};
#define N_ROWS  (sizeof bench_row / sizeof bench_row[0])
#define N_OEM   11u

static void row(int y, const char *s, uint16_t fg)
{
    int end = lcd_text(4, y, s, fg, C_BLACK);
    lcd_fill(end, y, 4 + COLS * 6 - end, 10, C_BLACK);
}

/* v holds the value times 10^decimals */
static char *fmt_fixed(char *p, int32_t v, unsigned decimals, unsigned width)
{
    char tmp[16], *q = tmp;
    uint32_t scale = 1, mag = (uint32_t)(v < 0 ? -v : v);
    for (unsigned i = 0; i < decimals; i++) scale *= 10u;
    if (v < 0) *q++ = '-';
    q = fmt_u(q, mag / scale);
    if (decimals) {
        *q++ = '.';
        uint32_t frac = mag % scale;
        for (uint32_t d = scale / 10u; d; d /= 10u)
            *q++ = (char)('0' + frac / d % 10u);
    }
    *q = 0;
    unsigned n = (unsigned)(q - tmp);
    while (n < width--) *p++ = ' ';
    return fmt_s(p, tmp);
}

static uint32_t settle_sum(unsigned ms)
{
    delay_ms(ms);
    uint32_t sum = 0;
    for (unsigned i = 0; i < SAMPLES; i++)
        sum += adc_read(ADC_CH_INPUT);
    return sum;
}

static uint16_t peak(int want_max)
{
    uint16_t best = want_max ? 0 : 4095;
    for (unsigned i = 0; i < PEAK_READS; i++) {
        uint16_t v = adc_read(ADC_CH_INPUT);
        if (want_max ? v > best : v < best)
            best = v;
    }
    return best;
}

static void sweep(void)
{
    char buf[COLS + 8], *p;
    row(STATUS_Y, "Sweeping, about 6 s...", C_YELLOW);
    row(STATUS_Y + 12, "", C_BLACK);

    uint32_t vdda = adc_vdda_mv();
    uint16_t zero[2];
    int32_t delta_c[2][8] = { { 0 } };          /* centi-counts by relay, mux */

    for (unsigned relay = 0; relay < 2; relay++) {
        afe_select(relay, MUX_GROUND, 1);
        zero[relay] = (uint16_t)((settle_sum(RELAY_SETTLE) + SAMPLES / 2) / SAMPLES);
    }

    for (unsigned i = 0; i < N_ROWS; i++) {
        unsigned relay = bench_row[i].relay, mux = bench_row[i].mux;
        afe_select(relay, mux, 1);
        gpio_clr(GPIOA, PIN_GEN);
        uint32_t lo = settle_sum(RELAY_SETTLE);
        gpio_set(GPIOA, PIN_GEN);
        uint32_t hi = settle_sum(STEP_SETTLE);
        uint32_t step_mv = adc_read_avg(0, 16) * vdda / 4095u;
        gpio_clr(GPIOA, PIN_GEN);

        int32_t dc = ((int32_t)hi - (int32_t)lo) * 100 / (int32_t)SAMPLES;
        delta_c[relay][mux] = dc;
        uint32_t mag = (uint32_t)(dc < 0 ? -dc : dc);
        uint32_t hi_avg = (hi + SAMPLES / 2) / SAMPLES;

        p = i < N_OEM ? fmt_col(buf, (int32_t)i, 2) : fmt_s(buf, "  ");
        *p++ = ' ';
        p = fmt_s(p, bench_row[i].label);
        p = fmt_pad(p, buf, 9);
        p = fmt_col(p, (int32_t)relay, 1);
        p = fmt_col(p, (int32_t)mux, 2);
        p = fmt_col(p, (int32_t)((lo + SAMPLES / 2) / SAMPLES), 6);
        p = fmt_col(p, (int32_t)hi_avg, 6);
        p = fmt_fixed(p, dc, 2, 9);
        if (hi_avg >= CLIP_HI)
            p = fmt_s(p, "      clip");
        else if (mag)
            p = fmt_fixed(p, (int32_t)((step_mv * 100000u + mag / 2u) / mag), 1, 10);
        else
            p = fmt_s(p, "         -");
        row(ROW_Y0 + (int)i * ROW_H, buf, i < N_OEM ? C_WHITE : C_CYAN);
    }

    /* AC coupled, a settled step swings the input past zero in both
       directions, which shows where the amplifier clips below zero. */
    afe_select(0, 0, 0);
    gpio_clr(GPIOA, PIN_GEN);
    delay_ms(AC_SETTLE);
    gpio_set(GPIOA, PIN_GEN);
    uint16_t ac_max = peak(1);
    delay_ms(AC_SETTLE);
    gpio_clr(GPIOA, PIN_GEN);
    uint16_t ac_min = peak(0);

    afe_select(1, 5, 1);

    p = fmt_s(buf, "VDDA ");
    p = fmt_milli(p, vdda, 3);
    p = fmt_s(p, "  mux6 ground R0 ");
    p = fmt_u(p, zero[0]);
    p = fmt_s(p, " R1 ");
    fmt_u(p, zero[1]);
    row(STATUS_Y, buf, C_CYAN);

    p = fmt_s(buf, "relay ratio M4");
    for (unsigned m = 4; m <= 5; m++) {
        if (m == 5)
            p = fmt_s(p, " M5");
        int32_t on = delta_c[1][m];
        p = on ? fmt_fixed(p, delta_c[0][m] * 100 / on, 2, 7) : fmt_s(p, "      -");
    }
    p = fmt_s(p, "  AC min ");
    p = fmt_u(p, ac_min);
    p = fmt_s(p, " max ");
    fmt_u(p, ac_max);
    row(STATUS_Y + 12, buf, C_CYAN);
}

void range_enter(void)
{
    gen_set(0, 0);
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    lcd_text(4, 4, "Range bench: x1 probe on CAL, clip on GND", C_YELLOW, C_BLACK);
    lcd_text(4, 16, "RUN starts a sweep, MODE returns to settings", C_GREY, C_BLACK);
    lcd_text(4, 30, "ix label R M   low  high    delta    mV/100", C_GREY, C_BLACK);
    row(STATUS_Y, "Press RUN to sweep, about 6 s", C_WHITE);
}

void range_update(uint32_t pressed)
{
    if (pressed & (1u << BTN_RUN | 1u << BTN_OK))
        sweep();
}
