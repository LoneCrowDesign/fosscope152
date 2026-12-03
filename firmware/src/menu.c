/* Settings page. LEFT and RIGHT step up and down the list, UP and DOWN
   change an option, RUN or OK runs an action, and MODE returns to the
   trace. */
#include "menu.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "lcd.h"
#include "scope.h"
#include "settings.h"

#define ZC_RATE      10000u      /* 1000 samples span whole 50 and 60 Hz cycles */
#define ZC_N         1000u
#define ZC_SPREAD    80          /* counts of noise allowed on a shorted input */
#define ZC_OFFSET    150         /* counts a zero may sit from SET_ZERO_NOMINAL */

#define ITEM_Y   40
#define ITEM_H   12
#define VISIBLE  12              /* rows shown, the list scrolls past them */
#define STATUS_Y 196

/* The first four rows are actions run by RUN or OK, the rest options
   changed by UP and DOWN. */
enum row {
    ROW_ZERO, ROW_CLEAR, ROW_BENCH, ROW_WAVES, ROW_PROBE, ROW_AXES, ROW_MEAS1, ROW_MEAS2, ROW_MEAS3,
    ROW_TRIG, ROW_PULSE, ROW_WIDTH, ROW_HOLDOFF, ROW_NOISE, N_ROWS
};
static const char *const row_names[N_ROWS] = {
    "Zero calibration", "Clear zero calibration", "Range bench", "Waveform memory", "Probe", "Axis labels", "Bottom line 1",
    "Bottom line 2", "Bottom line 3", "Trigger type", "Pulse", "Pulse width",
    "Trigger holdoff", "Noise reject",
};

static unsigned sel, top;

static void line(int y, const char *s, uint16_t fg, uint16_t bg)
{
    int end = lcd_text(4, y, s, fg, bg);
    lcd_fill(end, y, LCD_W - end, 10, C_BLACK);
}

/* The setting row edits and how many values it takes, or 0 for an action. */
static uint8_t *option(unsigned row, unsigned *count)
{
    struct settings *g = &g_settings;
    *count = 2;
    switch (row) {
    case ROW_PROBE:   return &g->probe10;
    case ROW_AXES:    return &g->axis_labels;
    case ROW_MEAS1:
    case ROW_MEAS2:
    case ROW_MEAS3:   *count = MEAS_COUNT; return &g->meas[row - ROW_MEAS1];
    case ROW_TRIG:    return &g->trig_pulse;
    case ROW_PULSE:   return &g->pulse_longer;
    case ROW_WIDTH:   *count = TRIG_TIMES; return &g->pulse_width;
    case ROW_HOLDOFF: *count = TRIG_TIMES + 1u; return &g->holdoff;
    case ROW_NOISE:   return &g->noise_reject;
    default:          return 0;
    }
}

/* A 1-2-5 time from scope_trig_time, as 500us, 2ms or 1s. */
static char *fmt_trig_time(char *p, unsigned i)
{
    uint32_t ns = scope_trig_time(i);
    if (ns >= 1000000000u)
        return fmt_s(fmt_u(p, ns / 1000000000u), "s");
    if (ns >= 1000000u)
        return fmt_s(fmt_u(p, ns / 1000000u), "ms");
    return fmt_s(fmt_u(p, ns / 1000u), "us");
}

static void option_text(char *p, unsigned row, unsigned v)
{
    switch (row) {
    case ROW_PROBE:   fmt_s(p, v ? "x10" : "x1"); break;
    case ROW_TRIG:    fmt_s(p, v ? "Pulse width" : "Edge"); break;
    case ROW_PULSE:   fmt_s(p, v ? "longer than width" : "shorter than width"); break;
    case ROW_WIDTH:   fmt_trig_time(p, v); break;
    case ROW_HOLDOFF: if (v) fmt_trig_time(p, v - 1u); else fmt_s(p, "off"); break;
    case ROW_NOISE:
    case ROW_AXES:    fmt_s(p, v ? "on" : "off"); break;
    default:          fmt_s(p, scope_meas_name(v)); break;
    }
}

static void draw_items(void)
{
    if (sel < top) top = sel;
    if (sel >= top + VISIBLE) top = sel - VISIBLE + 1u;
    for (unsigned k = 0; k < VISIBLE && top + k < N_ROWS; k++) {
        unsigned i = top + k, count;
        int y = ITEM_Y + (int)k * ITEM_H;
        char buf[48];
        char *p = fmt_s(buf, row_names[i]);
        uint8_t *v = option(i, &count);
        if (v)
            option_text(fmt_pad(p, buf, 17), i, *v);
        line(y, buf, i == sel ? C_BLACK : C_WHITE, i == sel ? RGB(0, 160, 160) : C_BLACK);
        if ((k == 0 && top > 0) || (k == VISIBLE - 1u && top + VISIBLE < N_ROWS))
            lcd_text(LCD_W - 10, y, k ? "v" : "^", C_GREY, C_BLACK);
    }
}

/* Progress during zero calibration. */
static void show_progress(unsigned dc, unsigned r, unsigned counts)
{
    (void)counts;
    char buf[40], *p = fmt_s(buf, dc ? "Measured DC range " : "Measured AC range ");
    p = fmt_s(fmt_u(p, r + 1u), " of ");
    fmt_u(p, SET_RANGES);
    line(STATUS_Y + 12, buf, C_GREY, C_BLACK);
}

void menu_enter(void)
{
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    lcd_text(4, 4, "Settings", C_YELLOW, C_BLACK);
    lcd_text(4, 16, "LEFT/RIGHT choose, UP/DOWN change", C_GREY, C_BLACK);
    lcd_text(4, 26, "RUN or OK starts, MODE returns", C_GREY, C_BLACK);
    draw_items();
    line(STATUS_Y, "Zero calibration needs the probe tip on its", C_GREY, C_BLACK);
    line(STATUS_Y + 12, "own ground clip. It takes about 9 s.", C_GREY, C_BLACK);
    line(STATUS_Y + 24, "The About screen shows the zeros.", C_GREY, C_BLACK);
}

const char *zero_calibrate(void (*progress)(unsigned dc, unsigned r, unsigned counts))
{
    uint16_t z[2][SET_RANGES];
    gen_set(0, 0);
    for (unsigned pass = 0; pass < 2; pass++) {
        unsigned dc = pass == 0;
        for (unsigned r = 0; r < SET_RANGES; r++) {
            scope_afe(r, dc);
            /* The AC coupling capacitor needs far longer than the relays. */
            delay_ms(r == 0 ? (dc ? 300u : 1500u) : (dc ? 150u : 300u));
            struct acq_info info;
            if (acq_capture(ZC_RATE, ZC_N, &info) != 0)
                return "capture timed out";
            int32_t lo = 4095, hi = 0, sum = 0;
            for (unsigned i = 0; i < ZC_N; i++) {
                int32_t v = acq_buf[i];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
                sum += v;
            }
            int32_t mean = (sum + (int32_t)ZC_N / 2) / (int32_t)ZC_N;
            if (hi - lo > ZC_SPREAD)
                return "input not quiet, is the probe shorted?";
            if (mean < SET_ZERO_NOMINAL - ZC_OFFSET || mean > SET_ZERO_NOMINAL + ZC_OFFSET)
                return "zero far from nominal, is the probe shorted?";
            z[dc][r] = (uint16_t)mean;
            if (progress)
                progress(dc, r, (unsigned)mean);
        }
    }
    for (unsigned dc = 0; dc < 2; dc++)
        for (unsigned r = 0; r < SET_RANGES; r++)
            g_settings.zero[dc][r] = z[dc][r];
    return settings_save() == 0 ? 0 : "flash write failed";
}

int menu_update(uint32_t pressed)
{
    if (pressed & 1u << BTN_LEFT && sel > 0) {
        sel--;
        draw_items();
    }
    if (pressed & 1u << BTN_RIGHT && sel < N_ROWS - 1u) {
        sel++;
        draw_items();
    }
    unsigned count;
    uint8_t *v = option(sel, &count);
    if (v && pressed & (1u << BTN_UP | 1u << BTN_DOWN)) {
        int up = !!(pressed & 1u << BTN_UP);
        if (sel == ROW_WIDTH || sel == ROW_HOLDOFF) {
            if (up && *v < count - 1u) (*v)++;
            if (!up && *v > 0) (*v)--;
        } else {
            *v = (uint8_t)((*v + (up ? 1u : count - 1u)) % count);
        }
        settings_changed();
        draw_items();
        return 0;
    }
    if (v || !(pressed & (1u << BTN_RUN | 1u << BTN_OK)))
        return 0;
    if (sel == ROW_BENCH)
        return MENU_RANGE_BENCH;
    if (sel == ROW_WAVES)
        return MENU_WAVES;

    const char *err = 0;
    if (sel == ROW_ZERO) {
        line(STATUS_Y, "Measuring every range, DC then AC...", C_YELLOW, C_BLACK);
        line(STATUS_Y + 12, "", C_BLACK, C_BLACK);
        err = zero_calibrate(show_progress);
    } else {
        for (unsigned dc = 0; dc < 2; dc++)
            for (unsigned r = 0; r < SET_RANGES; r++)
                g_settings.zero[dc][r] = 0;
        if (settings_save() != 0)
            err = "flash write failed";
    }
    line(STATUS_Y, err ? err : "Saved.", err ? C_RED : C_GREEN, C_BLACK);
    line(STATUS_Y + 12, err ? "Nothing changed." : "", C_GREY, C_BLACK);
    line(STATUS_Y + 24, "", C_GREY, C_BLACK);
    return 0;
}
