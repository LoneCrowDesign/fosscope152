/* Signal generator screen. The CAL terminal puts out a square wave from
   TIM2, which the trace screen keeps running too, so the probe on CAL shows
   it. LEFT and RIGHT choose frequency, duty or output, and UP and DOWN
   change it, frequency in 1-2-5 steps. OK puts frequency or duty in edit,
   where LEFT and RIGHT pick a digit and UP and DOWN change it. RUN switches
   the output from any field. */
#include "gen.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "lcd.h"
#include "settings.h"

#define HZ_MIN       1u
#define HZ_MAX       1000000u
#define DIGITS       7               /* HZ_MAX has seven digits */
#define DUTY_MIN     1u
#define DUTY_MAX     99u
#define SCALE        3               /* big text is the 6x10 font at this size */
#define DIGIT_W      (6 * SCALE)
#define FREQ_X       40
#define FREQ_Y       60
#define DUTY_Y       122
#define OUT_Y        176
#define ACTUAL_Y     222
#define REPEAT_DELAY_MS 400u
#define REPEAT_MS       80u
#define C_FIELD      RGB(0, 160, 160)
#define C_EDIT       C_WHITE

enum { FIELD_FREQ, FIELD_DUTY, FIELD_OUT, FIELDS };

static unsigned field, editing;
static unsigned digit[2] = { 3, 1 };    /* per field, 0 is the units */
static uint32_t repeat_at;
static uint32_t actual_mhz;

static void big_text(int x, int y, const char *s, uint16_t fg)
{
    lcd_text_scaled(x, y, s, SCALE, fg, C_BLACK);
}

static void label(int y, const char *s, unsigned f)
{
    uint16_t bg = field != f ? C_BLACK : editing ? C_EDIT : C_FIELD;
    lcd_fill(4, y, 80, 10, C_BLACK);
    lcd_text(4, y, s, bg == C_BLACK ? C_GREY : C_BLACK, bg);
}

/* Next 1-2-5 value above hz, or below it when up is 0. */
static uint32_t step125(uint32_t hz, int up)
{
    uint32_t best = up ? HZ_MAX : HZ_MIN;
    for (uint32_t d = 1; d <= HZ_MAX; d *= 10u)
        for (unsigned k = 0; k < 3; k++) {
            uint32_t v = d * (k == 0 ? 1u : k == 1 ? 2u : 5u);
            if (v > HZ_MAX)
                break;
            if (up ? v > hz && v < best : v < hz && v > best)
                best = v;
        }
    return best;
}

/* value as n big digits from x, leading zeros grey, with the edited
   digit underlined. */
static void draw_digits(int x, int y, uint32_t value, int n, unsigned f)
{
    int lead = 1;
    for (int i = n - 1; i >= 0; i--) {
        uint32_t d = value;
        for (int k = 0; k < i; k++)
            d /= 10u;
        d %= 10u;
        if (d || i == 0)
            lead = 0;
        char s[2] = { (char)('0' + d), 0 };
        int dx = x + (n - 1 - i) * DIGIT_W;
        big_text(dx, y, s, lead ? C_GREY : C_WHITE);
        lcd_fill(dx, y + 10 * SCALE + 2, DIGIT_W - 2, 2,
                 editing && field == f && (unsigned)i == digit[f] ? C_CYAN : C_BLACK);
    }
}

/* value moved by step per press of up or down, held within lo and hi. */
static uint32_t nudge(uint32_t value, uint32_t step, int up, int down, uint32_t lo, uint32_t hi)
{
    if (up)
        value = value + step > hi ? hi : value + step;
    if (down)
        value = value > step + lo ? value - step : lo;
    return value;
}

static uint32_t apply(void)
{
    const struct settings *g = &g_settings;
    actual_mhz = gen_set(g->gen_on ? g->gen_hz : 0, g->gen_duty);
    return actual_mhz;
}

static void draw(void)
{
    const struct settings *g = &g_settings;
    char buf[32], *p;

    label(FREQ_Y - 14, "Frequency", FIELD_FREQ);
    draw_digits(FREQ_X, FREQ_Y, g->gen_hz, DIGITS, FIELD_FREQ);
    lcd_text(FREQ_X + DIGITS * DIGIT_W + 6, FREQ_Y + 10 * SCALE - 10, "Hz", C_WHITE, C_BLACK);

    label(DUTY_Y - 14, "Duty", FIELD_DUTY);
    draw_digits(FREQ_X, DUTY_Y, g->gen_duty, 2, FIELD_DUTY);
    big_text(FREQ_X + 2 * DIGIT_W, DUTY_Y, "%", C_WHITE);

    label(OUT_Y - 14, "Output", FIELD_OUT);
    big_text(FREQ_X, OUT_Y, g->gen_on ? "ON " : "OFF", g->gen_on ? C_GREEN : C_RED);

    uint32_t mhz = apply();
    p = fmt_s(buf, "Actual ");
    if (mhz)
        p = fmt_s(fmt_milli(p, mhz, 3), " Hz");
    else
        p = fmt_s(p, "off");
    fmt_pad(p, buf, 30);
    lcd_text(4, ACTUAL_Y, buf, C_GREY, C_BLACK);
}

void gen_enter(void)
{
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    lcd_text(4, 4, "Signal generator, square wave on CAL", C_YELLOW, C_BLACK);
    lcd_text(4, 16, "LEFT/RIGHT choose, UP/DOWN change", C_GREY, C_BLACK);
    lcd_text(4, 26, "OK edits digits, RUN output on/off", C_GREY, C_BLACK);
    draw();
}

void gen_update(uint32_t held, uint32_t pressed)
{
    struct settings *g = &g_settings;
    uint32_t act = pressed;
    const uint32_t rep = field == FIELD_OUT ? 0 : 1u << BTN_UP | 1u << BTN_DOWN;
    if (pressed & rep)
        repeat_at = g_ms + REPEAT_DELAY_MS;
    else if ((held & rep) && (int32_t)(g_ms - repeat_at) >= 0) {
        act |= held & rep;
        repeat_at = g_ms + REPEAT_MS;
    }
    if (!act)
        return;

    int up = !!(act & 1u << BTN_UP), down = !!(act & 1u << BTN_DOWN);
    int left = !!(act & 1u << BTN_LEFT), right = !!(act & 1u << BTN_RIGHT);
    if (act & 1u << BTN_OK && field != FIELD_OUT)
        editing = !editing;
    if (act & 1u << BTN_RUN)
        g->gen_on = !g->gen_on;
    if (!editing && left != right)
        field = (field + (right ? 1u : FIELDS - 1u)) % FIELDS;
    if (editing) {
        unsigned *dg = &digit[field];
        uint32_t step = 1;
        if (left && *dg < (field == FIELD_FREQ ? DIGITS - 1u : 1u)) (*dg)++;
        if (right && *dg > 0) (*dg)--;
        for (unsigned k = 0; k < *dg; k++)
            step *= 10u;
        if (field == FIELD_FREQ)
            g->gen_hz = nudge(g->gen_hz, step, up, down, HZ_MIN, HZ_MAX);
        else
            g->gen_duty = (uint8_t)nudge(g->gen_duty, step, up, down, DUTY_MIN, DUTY_MAX);
    } else if (field == FIELD_FREQ) {
        if (up != down)
            g->gen_hz = step125(g->gen_hz, up);
    } else if (field == FIELD_DUTY) {
        g->gen_duty = (uint8_t)nudge(g->gen_duty, 1, up, down, DUTY_MIN, DUTY_MAX);
    } else if (up != down) {
        g->gen_on = !g->gen_on;
    }
    settings_changed();
    draw();
}

const char *gen_put(const char *name, uint32_t v, int shown)
{
    static const char *const names[] = { "freq", "duty", "out" };
    unsigned i = 0;
    for (; i < 3; i++) {
        const char *a = names[i], *b = name;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b)
            break;
    }
    struct settings *g = &g_settings;
    if (i == 0) {
        if (v < HZ_MIN || v > HZ_MAX)
            return "freq is 1 to 1000000 Hz";
        g->gen_hz = v;
    } else if (i == 1) {
        if (v < DUTY_MIN || v > DUTY_MAX)
            return "duty is 1 to 99";
        g->gen_duty = (uint8_t)v;
    } else if (i == 2) {
        if (v > 1u)
            return "out is 0 or 1";
        g->gen_on = (uint8_t)v;
    } else {
        return "no such generator setting";
    }
    settings_changed();
    if (shown)
        draw();
    else
        apply();
    return 0;
}

uint32_t gen_actual_mhz(void)
{
    return actual_mhz;
}

void gen_restore(void)
{
    struct settings *g = &g_settings;
    if (g->gen_hz < HZ_MIN || g->gen_hz > HZ_MAX)
        g->gen_hz = 1000u;
    if (g->gen_duty < DUTY_MIN || g->gen_duty > DUTY_MAX)
        g->gen_duty = 50u;
    apply();
}
