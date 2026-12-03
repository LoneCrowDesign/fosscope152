/* Triggered trace screen. Each frame is one acq capture with the trigger
   searched in software and placed at the centre column. The plot is 12 by 8
   divisions of 25 pixels, one sample per column. Columns redraw one at a
   time over their previous trace segment, so the screen never blanks. */
#include "scope.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "lcd.h"
#include "settings.h"
#include "gen.h"
#include "shell.h"
#include "wave.h"

#define DIV      25
#define PLOT_X   10
#define PLOT_Y   20
#define PLOT_W   (12 * DIV)
#define PLOT_H   (8 * DIV)
#define MID_Y    (PLOT_H / 2)
#define PRE      (PLOT_W / 2)        /* samples left of the trigger */
#define TEXT_Y   5
#define MEAS_Y   (PLOT_Y + PLOT_H + 6)

#define CLIP_HI     3800
#define CLIP_LO     5
#define SETTLE_MS   50u              /* after a relay, mux or coupling change */
#define FRAME_MS    400u             /* longest capture before slow timebases shorten it */
#define ROLL_FRAME_MS 50u
#define MEAS_MS     250u             /* measurement line redraw period */
#define VPOS_MAX    400              /* pixels, about the analog headroom either side */
#define TRIG_MAX    (VPOS_MAX * 10 / DIV)
#define AUTO_SPAN_DIV   6                /* of the 8 vertical divisions */
#define AUTO_MARGIN     100              /* counts kept clear of the clips */
#define AUTO_SETTLE_MS  80u
#define AUTO_TRIES      6
#define AUTO_N          1024u
#define AUTO_RATE_SLOW  25000u           /* 41 ms window */
#define AUTO_RATE_FAST  500000u
#define AUTO_CYCLES     2                /* fewest periods on screen */
#define TRIG_HYST_PX    2                /* edge detector hysteresis */
#define NOISE_HYST_PX   10               /* with noise reject on */
#define REPEAT_DELAY_MS 400u
#define REPEAT_MS       60u
#define FAST_AFTER_MS   1000u            /* time cursors then move 5 columns a step */

#define C_GRID  RGB(72, 72, 72)
#define C_TRACE C_YELLOW
#define C_FOCUS RGB(0, 160, 160)
#define C_EDIT  C_WHITE               /* behind a cursor label while OK has it in edit */
#define C_PROBE10 RGB(255, 150, 0)    /* V/div label while the ×10 probe setting is on */
#define C_AXIS  RGB(130, 130, 130)
#define AXIS_MAX 16
#define TICK_W   6                /* volt label tick at the plot's left edge */

/* uv100 is the measured input change per 100 ADC counts, in microvolts,
   from the range bench in docs/hardware-map.md. */
static const struct {
    uint8_t relay, mux;
    uint32_t nominal_uv, uv100;
} ranges[] = {
    { 0, 0, 10000u,     11500u },
    { 0, 1, 20000u,     23000u },
    { 0, 2, 50000u,     57000u },
    { 0, 3, 100000u,    114000u },
    { 0, 4, 200000u,    226000u },
    { 1, 0, 500000u,    500000u },
    { 1, 1, 1000000u,   998000u },
    { 1, 2, 2000000u,   2470000u },
    { 1, 3, 5000000u,   4940000u },
    { 1, 4, 10000000u,  9820000u },
    { 1, 5, 20000000u,  19600000u },
};
#define N_RANGES (sizeof ranges / sizeof ranges[0])
_Static_assert(N_RANGES == SET_RANGES, "settings hold one zero per range");

/* 25 samples per division, rates in millihertz. 50 µs/div is the fastest
   at one sample per column. From ROLL_TB on the screen scrolls instead of
   waiting seconds for a triggered frame. */
static const struct { const char *label; uint32_t rate_mhz; } timebases[] = {
    { "50us", 500000000u }, { "100us", 250000000u }, { "200us", 125000000u },
    { "500us", 50000000u }, { "1ms", 25000000u },    { "2ms", 12500000u },
    { "5ms", 5000000u },    { "10ms", 2500000u },    { "20ms", 1250000u },
    { "50ms", 500000u },    { "100ms", 250000u },    { "200ms", 125000u },
    { "500ms", 50000u },    { "1s", 25000u },        { "2s", 12500u },
    { "5s", 5000u },        { "10s", 2500u },
};
#define ROLL_TB 10u
#define N_TIMEBASES (sizeof timebases / sizeof timebases[0])
_Static_assert(N_TIMEBASES == SCOPE_TIMEBASES, "saved waveforms index the time bases");
_Static_assert(WAVE_N == PLOT_W && SCOPE_PLOT_H == PLOT_H, "a saved waveform is one frame");

/* LEFT and RIGHT step the highlight through these in order, wrapping. */
enum focus {
    FOCUS_VDIV, FOCUS_TIME, FOCUS_COUPLING, FOCUS_SLOPE, FOCUS_LEVEL, FOCUS_MODE,
    FOCUS_POS, FOCUS_CUR1, FOCUS_CUR2, FOCUS_COUNT
};
enum trig_mode { TRIG_AUTO, TRIG_NORM, TRIG_SINGLE, TRIG_MODES };

static struct {
    uint8_t range, timebase, dc, run, focus, slope, mode;   /* slope 0 rising, 1 falling, 2 either */
    int16_t vpos;        /* pixels the zero line sits above the centre */
    int16_t trig;        /* trigger level in tenths of a division above zero */
} st = { 6, 3, 1, 1, FOCUS_VDIV, 0, TRIG_AUTO, -50, 16 };
static uint8_t editing;                /* OK put the highlighted cursor in edit */

static struct acq_info cap_info;
static unsigned cap_n;
static uint8_t cap_range;              /* range the capture used */
static uint8_t shown_valid;            /* acq_buf still holds the shown frame */
static unsigned shown_start;           /* acq_buf index of column 0 */
static unsigned shown_from;            /* first column with data */
static uint32_t roll_total;            /* samples since the roll started */
static unsigned roll_head;
static uint32_t roll_read_us;          /* micros() at the last head read */
static uint32_t roll_drawn_at, roll_drawn_total;
static uint32_t scan_total;            /* ring samples checked for the Single trigger */
static uint32_t trig_at;               /* ring sample count at the Single edge */
static uint8_t trig_seen;
static const char *shown_state = "";
static uint8_t shown_clipped;
static uint32_t settle_until;
static uint32_t repeat_at, hold_since;

/* Trace segment drawn in each column, lo > hi when empty. Rows are plot
   rows, 0 at the top. */
static uint8_t seg_lo[PLOT_W], seg_hi[PLOT_W];
static int zero_mark_y = -1, trig_mark_y = -1;

/* Cursor i is a voltage line cur_v[i] tenths of a division above the zero
   line and a time line at plot column cur_t[i]. They show while C1 or C2
   has the focus. drawn_* hold what is on screen, -1 for nothing. */
static int16_t cur_v[2] = { 10, 0 }, cur_t[2] = { 100, 200 };
static const uint16_t cur_color[2] = { RGB(255, 96, 255), RGB(80, 255, 80) };
static const uint16_t cur_dim[2] = { RGB(170, 70, 170), RGB(40, 150, 40) };
static int drawn_row[2] = { -1, -1 }, drawn_col[2] = { -1, -1 };

static int cursors_on(void)
{
    return st.focus == FOCUS_CUR1 || st.focus == FOCUS_CUR2;
}

static int32_t gain_for(unsigned r)
{
    return (int32_t)((uint64_t)DIV * ranges[r].uv100 * 65536u
                     / (100u * (uint64_t)ranges[r].nominal_uv));
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* ADC counts at 0 V on range r in the current coupling. */
static int32_t zero_of(unsigned r)
{
    uint16_t z = g_settings.zero[st.dc][r];
    return z ? z : SET_ZERO_NOMINAL;
}

static int32_t counts_to_uv(int32_t counts, unsigned r)
{
    return (int32_t)((int64_t)counts * (int64_t)ranges[r].uv100 / 100);
}

/* Volts at the probe tip, from microvolts at the scope input. Every
   voltage on the trace screen goes through here or range_label, so these
   two carry the ×10 probe setting. */
static char *fmt_volts(char *p, int64_t uv)
{
    if (g_settings.probe10)
        uv *= 10;
    if (uv < 0) {
        *p++ = '-';
        uv = -uv;
    }
    if (uv >= 1000000)
        return fmt_s(fmt_milli(p, (uint32_t)(uv / 1000), 2), "V");
    return fmt_s(fmt_milli(p, (uint32_t)uv, 1), "mV");
}

/* V/div of range r at the probe tip, as 500mV or 2V. */
static char *range_label(char *p, unsigned r, unsigned probe10)
{
    uint32_t uv = ranges[r].nominal_uv * (probe10 ? 10u : 1u);
    if (uv >= 1000000u)
        return fmt_s(fmt_u(p, uv / 1000000u), "V");
    return fmt_s(fmt_u(p, uv / 1000u), "mV");
}

/* Axis labels, part of the graticule like the grid dots, so grid_col
   repaints them wherever the trace or a cursor passed. Volts mark whole
   divisions from the zero line, each above a tick at its level, and time
   from the trigger, or from the newest sample in roll, sits under every
   second vertical line. tick is -1 for a time label. */
struct axis_label { int16_t col, row, tick; uint8_t len; char s[9]; };
static struct axis_label axis[AXIS_MAX];
static unsigned n_axis;

static void axis_col(int col, int lo, int hi)
{
    const struct font *f = &font_6x10;
    for (unsigned i = 0; i < n_axis; i++) {
        const struct axis_label *a = &axis[i];
        if (a->tick >= lo && a->tick <= hi && col < TICK_W)
            lcd_fill(PLOT_X + col, PLOT_Y + a->tick, 1, 1, C_AXIS);
        int dx = col - a->col;
        if (dx < 0 || dx >= a->len * f->w || a->row > hi || a->row + f->h - 1 < lo)
            continue;
        unsigned ch = (unsigned char)a->s[dx / f->w];
        if (ch < f->first || ch > f->last)
            continue;
        const unsigned char *g = f->rows + (ch - f->first) * f->h;
        unsigned bit = 0x80u >> (dx % f->w);
        for (int r = lo > a->row ? lo - a->row : 0; r < f->h && a->row + r <= hi; r++)
            if (g[r] & bit)
                lcd_fill(PLOT_X + col, PLOT_Y + a->row + r, 1, 1, C_AXIS);
    }
}

static void grid_dot(int col, int row)
{
    lcd_fill(PLOT_X + col, PLOT_Y + row, 1, 1, C_GRID);
}

/* Repaints the dotted grid in one column between rows lo and hi. */
static void grid_col(int col, int lo, int hi)
{
    if (col % DIV == 0 && col) {
        for (int row = (lo + 4) / 5 * 5; row <= hi; row += 5)
            if (row)
                grid_dot(col, row);
    }
    if (col % 5 == 0) {
        for (int row = (lo + DIV - 1) / DIV * DIV; row <= hi; row += DIV)
            if (row)
                grid_dot(col, row);
    }
    axis_col(col, lo, hi);
}

static int cursor_row(unsigned i)
{
    return MID_Y - st.vpos - cur_v[i] * DIV / 10;
}

static void draw_cursors(void)
{
    if (!cursors_on())
        return;
    for (unsigned i = 0; i < 2; i++) {
        uint16_t c = (st.focus == FOCUS_CUR1 + i) ? cur_color[i] : cur_dim[i];
        int row = cursor_row(i);
        drawn_row[i] = -1;
        if (row >= 0 && row < PLOT_H) {
            for (int col = 0; col < PLOT_W; col += 3)
                lcd_fill(PLOT_X + col, PLOT_Y + row, 2, 1, c);
            drawn_row[i] = row;
        }
        for (int r = 0; r < PLOT_H; r += 3)
            lcd_fill(PLOT_X + cur_t[i], PLOT_Y + r, 1, 2, c);
        drawn_col[i] = cur_t[i];
    }
}

/* Clears drawn cursor lines back to grid. The trace under them comes back
   with the next draw_trace. */
static void erase_cursors(void)
{
    for (unsigned i = 0; i < 2; i++) {
        if (drawn_row[i] >= 0) {
            lcd_fill(PLOT_X, PLOT_Y + drawn_row[i], PLOT_W, 1, C_BLACK);
            for (int col = 0; col < PLOT_W; col++)
                grid_col(col, drawn_row[i], drawn_row[i]);
            drawn_row[i] = -1;
        }
        if (drawn_col[i] >= 0) {
            lcd_fill(PLOT_X + drawn_col[i], PLOT_Y, 1, PLOT_H, C_BLACK);
            grid_col(drawn_col[i], 0, PLOT_H - 1);
            drawn_col[i] = -1;
        }
    }
}

static void draw_frame(void)
{
    lcd_fill(PLOT_X - 1, PLOT_Y - 1, PLOT_W + 2, 1, C_GREY);
    lcd_fill(PLOT_X - 1, PLOT_Y + PLOT_H, PLOT_W + 2, 1, C_GREY);
    lcd_fill(PLOT_X - 1, PLOT_Y, 1, PLOT_H, C_GREY);
    lcd_fill(PLOT_X + PLOT_W, PLOT_Y, 1, PLOT_H, C_GREY);
    lcd_fill(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, C_BLACK);
    for (int col = 0; col < PLOT_W; col++) {
        grid_col(col, 0, PLOT_H - 1);
        seg_lo[col] = 1;
        seg_hi[col] = 0;
    }
    drawn_row[0] = drawn_row[1] = drawn_col[0] = drawn_col[1] = -1;
    lcd_fill(PLOT_X + PRE - 2, PLOT_Y - 4, 5, 3, C_CYAN);   /* trigger time */
    n_axis = 0;
}

/* v thousandths of a unit with trailing zeros dropped, as 1.5 or -0.25. */
static char *fmt_trim(char *p, int64_t v)
{
    if (v < 0) {
        *p++ = '-';
        v = -v;
    }
    p = fmt_u(p, (uint32_t)(v / 1000));
    uint32_t f = (uint32_t)(v % 1000);
    if (f) {
        *p++ = '.';
        for (uint32_t d = 100; f; d /= 10) {
            *p++ = (char)('0' + f / d);
            f %= d;
        }
        *p = 0;
    }
    return p;
}

static void axis_set(struct axis_label *a, int col, int row, int tick, const char *s)
{
    unsigned n = 0;
    while (s[n] && n < sizeof a->s - 1u) {
        a->s[n] = s[n];
        n++;
    }
    a->s[n] = 0;
    a->len = (uint8_t)n;
    a->col = (int16_t)col;
    a->row = (int16_t)row;
    a->tick = (int16_t)tick;
}

static unsigned axis_build(struct axis_label *a)
{
    char buf[16];
    unsigned n = 0;
    if (!g_settings.axis_labels)
        return 0;
    int64_t uv_div = (int64_t)ranges[st.range].nominal_uv * (g_settings.probe10 ? 10 : 1);
    /* Levels stay clear of the time labels along the bottom. */
    for (int k = PLOT_H / DIV; k >= -PLOT_H / DIV; k--) {
        int level = MID_Y - st.vpos - k * DIV;
        if (level < 11 || level > PLOT_H - 14)
            continue;
        int64_t uv = k * uv_div;
        if (!uv)
            fmt_s(buf, "0");
        else if (uv >= 1000000 || uv <= -1000000)
            fmt_s(fmt_trim(buf, uv / 1000), "V");
        else
            fmt_s(fmt_trim(buf, uv), "mV");
        axis_set(&a[n++], 1, level - 11, level, buf);
    }
    /* Single at a roll time base rolls while it waits, then shows the
       trigger at the centre once it stops. */
    int roll = st.timebase >= ROLL_TB && (st.mode != TRIG_SINGLE || st.run);
    int64_t ns_col = 1000000000000LL / timebases[st.timebase].rate_mhz;
    for (int col = 2 * DIV; col < PLOT_W; col += 2 * DIV) {
        int64_t ns = (int64_t)(col - (roll ? PLOT_W : PRE)) * ns_col, mag = ns < 0 ? -ns : ns;
        if (!ns)
            fmt_s(buf, "0");
        else if (mag >= 1000000000)
            fmt_s(fmt_trim(buf, ns / 1000000), "s");
        else if (mag >= 1000000)
            fmt_s(fmt_trim(buf, ns / 1000), "ms");
        else
            fmt_s(fmt_trim(buf, ns), "us");
        unsigned len = 0;
        while (buf[len]) len++;
        axis_set(&a[n++], col - (int)len * 3, PLOT_H - 11, -1, buf);
    }
    return n;
}

/* Repaints the labels when the settings they show change. Clearing an old
   label takes the trace with it, so the trace's stored segments go back. */
static void axis_update(void)
{
    struct axis_label next[AXIS_MAX], old[AXIS_MAX];
    unsigned n = axis_build(next), n_old = n_axis, same = n == n_axis;
    for (unsigned i = 0; same && i < n; i++) {
        const struct axis_label *x = &next[i], *y = &axis[i];
        same = x->col == y->col && x->row == y->row && x->tick == y->tick && x->len == y->len;
        for (unsigned k = 0; same && k < x->len; k++)
            same = x->s[k] == y->s[k];
    }
    if (same)
        return;
    for (unsigned i = 0; i < n_old; i++)
        old[i] = axis[i];
    for (unsigned i = 0; i < n; i++)
        axis[i] = next[i];
    n_axis = n;
    for (unsigned i = 0; i < n_old + n; i++) {
        const struct axis_label *a = i < n_old ? &old[i] : &axis[i - n_old];
        int lo = a->row, hi = a->tick > a->row + 9 ? a->tick : a->row + 9;
        int c0 = clamp(a->tick >= 0 ? 0 : a->col, 0, PLOT_W - 1);
        int c1 = clamp(a->col + a->len * 6 - 1, TICK_W - 1, PLOT_W - 1);
        if (i < n_old)
            lcd_fill(PLOT_X + c0, PLOT_Y + lo, c1 - c0 + 1, hi - lo + 1, C_BLACK);
        for (int col = c0; col <= c1; col++) {
            grid_col(col, lo, hi);
            int s0 = seg_lo[col] > lo ? seg_lo[col] : lo, s1 = seg_hi[col] < hi ? seg_hi[col] : hi;
            if (i < n_old && s0 <= s1)
                lcd_fill(PLOT_X + col, PLOT_Y + s0, 1, s1 - s0 + 1, C_TRACE);
        }
    }
    if (n_old)
        draw_cursors();
}

/* A 6 by 3 marker in the strip left or right of the plot. */
static void side_mark(int x, int *last_y, int row, uint16_t color)
{
    int y = PLOT_Y + clamp(row, 0, PLOT_H - 1) - 1;
    if (*last_y == y)
        return;
    if (*last_y >= 0)
        lcd_fill(x, *last_y, 6, 3, C_BLACK);
    lcd_fill(x, y, 6, 3, color);
    *last_y = y;
}

static void draw_markers(void)
{
    side_mark(2, &zero_mark_y, MID_Y - st.vpos, C_TRACE);
    side_mark(PLOT_X + PLOT_W + 2, &trig_mark_y, MID_Y - st.vpos - st.trig * DIV / 10, C_CYAN);
}

static void label_bg(int x, const char *s, int width, uint16_t fg, uint16_t bg)
{
    char buf[16], *p = fmt_s(buf, s);
    fmt_pad(p, buf, (unsigned)width);
    lcd_text(x, TEXT_Y, buf, bg == C_BLACK ? fg : C_BLACK, bg);
}

static void label(int x, const char *s, int width, unsigned field, uint16_t fg)
{
    label_bg(x, s, width, fg, st.focus == field ? C_FOCUS : C_BLACK);
}

static int32_t trig_uv(unsigned r)
{
    return (int32_t)((int64_t)st.trig * ranges[r].nominal_uv / 10);
}

static int32_t trig_counts(unsigned r)
{
    return (int32_t)((int64_t)trig_uv(r) * 100 / ranges[r].uv100);
}

static void stream_frame(const char *trig_state, int clipped);

static void draw_status(const char *trig_state, int clipped)
{
    char buf[20];
    static const char *const mode_names[TRIG_MODES] = { "Auto", "Norm", "Sngl" };
    static const char *const slope_text[3] = { "/", "\\", "/\\" };
    int armed = st.run && st.mode == TRIG_SINGLE;
    label_bg(4, !st.run ? "STOP" : armed ? "ARM" : "RUN", 4,
             !st.run ? C_RED : armed ? C_YELLOW : C_GREEN, C_BLACK);
    range_label(buf, st.range, g_settings.probe10);
    label(36, buf, 5, FOCUS_VDIV, g_settings.probe10 ? C_PROBE10 : C_WHITE);
    label(72, timebases[st.timebase].label, 5, FOCUS_TIME, C_WHITE);
    label(108, st.dc ? "DC" : "AC", 2, FOCUS_COUPLING, C_WHITE);
    label(126, g_settings.trig_pulse ? (st.slope == 1 ? "P-" : "P+") : slope_text[st.slope],
          2, FOCUS_SLOPE, C_CYAN);
    fmt_volts(buf, trig_uv(st.range));
    label(144, buf, 7, FOCUS_LEVEL, C_CYAN);
    label(194, mode_names[st.mode], 4, FOCUS_MODE, C_CYAN);
    label_bg(224, trig_state, 6, C_GREY, C_BLACK);
    label_bg(266, clipped ? "CLIP" : "", 4, C_RED, C_BLACK);
    /* Position and the cursors have no value on this line, so their stop
       shows only while highlighted. */
    if (st.focus == FOCUS_POS)
        label_bg(296, "Pos", 3, C_WHITE, C_FOCUS);
    else if (cursors_on())
        label_bg(296, st.focus == FOCUS_CUR1 ? "C1" : "C2", 3, C_WHITE,
                 editing ? C_EDIT : cur_color[st.focus == FOCUS_CUR2]);
    else
        label_bg(296, "", 3, C_WHITE, C_BLACK);
    axis_update();
    stream_frame(trig_state, clipped);
}

/* Column col shows acq_buf[(start + col) mod ACQ_RING]. Columns left of
   from have no data yet and are cleared. The frame also goes to last, for
   the waveform memory. */
static struct wave last;
static uint8_t last_valid;
static uint32_t frame_seq;

static void draw_trace(unsigned start, unsigned from, unsigned r)
{
    int32_t g = gain_for(r), zero = zero_of(r);
    int prev = -1;
    for (int col = 0; col < PLOT_W; col++) {
        int x = PLOT_X + col;
        if (seg_lo[col] <= seg_hi[col]) {
            lcd_fill(x, PLOT_Y + seg_lo[col], 1, seg_hi[col] - seg_lo[col] + 1, C_BLACK);
            grid_col(col, seg_lo[col], seg_hi[col]);
        }
        if ((unsigned)col < from) {
            seg_lo[col] = 1;
            seg_hi[col] = 0;
            continue;
        }
        int32_t c = (int32_t)acq_buf[(start + (unsigned)col) & (ACQ_RING - 1u)] - zero;
        int y = clamp(MID_Y - st.vpos - (int)((c * g) >> 16), 0, PLOT_H - 1);
        int lo = prev < 0 ? y : (prev < y ? prev : y);
        int hi = prev < 0 ? y : (prev > y ? prev : y);
        prev = y;
        lcd_fill(x, PLOT_Y + lo, 1, hi - lo + 1, C_TRACE);
        seg_lo[col] = (uint8_t)lo;
        seg_hi[col] = (uint8_t)hi;
    }
    draw_cursors();

    last.i = (struct wave_info){
        .range = (uint8_t)r, .timebase = st.timebase, .dc = st.dc, .slope = st.slope,
        .probe10 = g_settings.probe10, .from = (uint16_t)from, .zero = (uint16_t)zero,
        .vpos = st.vpos, .trig = st.trig,
        .ticks = cap_info.ticks, .timer_hz = cap_info.timer_hz,
    };
    for (unsigned col = 0; col < PLOT_W; col++)
        last.s[col] = col < from ? (uint16_t)zero : acq_buf[(start + col) & (ACQ_RING - 1u)];
    last_valid = 1;
    frame_seq++;
}

static uint8_t *put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
}

static uint8_t *put32(uint8_t *p, uint32_t v)
{
    return put16(put16(p, v), v >> 16);
}

/* s in n bytes, zero-padded. */
static uint8_t *put_text(uint8_t *p, const char *s, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = *s ? (uint8_t)*s++ : 0;
    return p + n;
}

/* The trace screen's state and its last frame, little-endian, for
   web/index.html, which reads the same offsets. seq counts frames, so a
   packet with an unchanged seq repeats the trace. Labels are as the
   screen shows them, ×10 probe included. Samples are ADC counts, and a
   count is frame_uv100 / 100 microvolts at the scope input. The trigger
   options fill bytes that pad the rest, at 87, 93, 102 and 103. The
   generator follows the samples, as Hz, the millihertz the timer makes,
   duty and output, so the offsets before it hold for older readers. */
#define STREAM_VERSION 1u
#define STREAM_BYTES   (112u + 2u * WAVE_N + 12u)

static void stream_frame(const char *trig_state, int clipped)
{
    static uint8_t b[STREAM_BYTES];
    if (!shell_streaming())
        return;
    char text[12];
    const struct wave_info *i = &last.i;
    uint8_t *p = b;
    *p++ = STREAM_VERSION;
    *p++ = st.range; *p++ = st.timebase; *p++ = st.dc; *p++ = st.run;
    *p++ = st.focus; *p++ = st.slope; *p++ = st.mode; *p++ = editing;
    *p++ = g_settings.probe10; *p++ = g_settings.trig_pulse; *p++ = (uint8_t)clipped;
    for (unsigned k = 0; k < SET_MEAS; k++)
        *p++ = g_settings.meas[k];
    *p++ = last_valid;
    p = put16(put16(p, (uint16_t)st.vpos), (uint16_t)st.trig);
    for (unsigned k = 0; k < 2; k++)
        p = put16(p, (uint16_t)cur_v[k]);
    for (unsigned k = 0; k < 2; k++)
        p = put16(p, (uint16_t)cur_t[k]);
    p = put_text(p, trig_state, 8);
    p = put32(put32(p, g_ms), frame_seq);
    p = put32(put32(p, ranges[i->range].uv100), ranges[i->range].nominal_uv);
    p = put32(put32(p, ranges[st.range].nominal_uv), timebases[st.timebase].rate_mhz);
    range_label(text, st.range, g_settings.probe10);
    p = put_text(p, text, 8);
    p = put_text(p, timebases[st.timebase].label, 8);
    fmt_volts(text, trig_uv(st.range));
    p = put_text(p, text, 10);
    *p++ = g_settings.axis_labels;
    *p++ = g_settings.pulse_longer;
    *p++ = i->range; *p++ = i->timebase; *p++ = i->dc; *p++ = i->slope;
    *p++ = i->probe10; *p++ = g_settings.pulse_width;
    p = put16(put16(p, i->from), i->zero);
    p = put16(put16(p, (uint16_t)i->vpos), (uint16_t)i->trig);
    *p++ = g_settings.holdoff;
    *p++ = g_settings.noise_reject;
    p = put32(p, i->ticks);
    p = put32(p, i->timer_hz);
    for (unsigned k = 0; k < WAVE_N; k++)
        p = put16(p, last.s[k]);
    p = put32(put32(p, g_settings.gen_hz), gen_actual_mhz());
    *p++ = g_settings.gen_duty;
    *p++ = g_settings.gen_on;
    *p++ = 0;
    *p++ = 0;
    shell_frame(b, (unsigned)(p - b));
}

const struct wave *scope_last(void)
{
    return last_valid ? &last : 0;
}

char *scope_wave_text(char *p, const struct wave_info *i)
{
    p = fmt_s(range_label(p, i->range, i->probe10), " ");
    p = fmt_s(fmt_s(p, timebases[i->timebase].label), i->dc ? " DC" : " AC");
    return i->probe10 ? fmt_s(p, " x10") : p;
}

int scope_wave_row(const struct wave *w, unsigned k)
{
    int32_t c = (int32_t)w->s[k] - w->i.zero;
    return clamp(MID_Y - w->i.vpos - (int)((c * gain_for(w->i.range)) >> 16), 0, PLOT_H - 1);
}

/* Edge detector with hysteresis. A sample hyst counts on the far side of
   level arms it, and the next sample across level fires and disarms it. */
struct edge { int32_t level, hyst; uint8_t falling, armed; };

static int edge_step(struct edge *e, int32_t v)
{
    if (e->falling) v = 2 * e->level - v;
    if (v < e->level - e->hyst) {
        e->armed = 1;
    } else if (e->armed && v >= e->level) {
        e->armed = 0;
        return 1;
    }
    return 0;
}

/* Pulse widths and holdoffs, 1-2-5 from 2 us to 1 s, in nanoseconds. */
static const uint32_t trig_times[TRIG_TIMES] = {
    2000u, 5000u, 10000u, 20000u, 50000u, 100000u, 200000u, 500000u,
    1000000u, 2000000u, 5000000u, 10000000u, 20000000u, 50000000u,
    100000000u, 200000000u, 500000000u, 1000000000u,
};

uint32_t scope_trig_time(unsigned i)
{
    return trig_times[i < TRIG_TIMES ? i : TRIG_TIMES - 1u];
}

/* Trigger detector, fed samples in order with their index. Edge type
   fires on the slope's crossings. Pulse type fires on the trailing edge
   of a pulse, positive unless the slope is falling, whose width passes the
   shorter or longer test. After a trigger, holdoff ignores the next ones
   for its span. fired counts triggers up to 2, so a caller can wait for a
   holdoff chain to line up. */
struct trig {
    struct edge rise, fall;
    uint8_t pulse, slope, longer, in_pulse, fired;
    uint32_t width, holdoff;           /* samples */
    uint32_t start, last;              /* pulse leading edge, last trigger */
};

static uint32_t ns_to_samples(uint32_t ns)
{
    return (uint32_t)((uint64_t)ns * timebases[st.timebase].rate_mhz / 1000000000000ull);
}

/* Takes the current settings for range r, keeping the detector's state. */
static void trig_config(struct trig *t, unsigned r)
{
    const struct settings *g = &g_settings;
    int32_t hyst = ((g->noise_reject ? NOISE_HYST_PX : TRIG_HYST_PX) << 16) / gain_for(r);
    if (hyst < 4) hyst = 4;
    t->rise.level = t->fall.level = zero_of(r) + trig_counts(r);
    t->rise.hyst = t->fall.hyst = hyst;
    t->rise.falling = 0;
    t->fall.falling = 1;
    t->pulse = g->trig_pulse;
    t->slope = st.slope;
    t->longer = g->pulse_longer;
    t->width = ns_to_samples(scope_trig_time(g->pulse_width));
    t->holdoff = g->holdoff ? ns_to_samples(scope_trig_time(g->holdoff - 1u)) : 0;
}

static void trig_reset(struct trig *t)
{
    t->rise.armed = t->fall.armed = 0;
    t->in_pulse = 0;
    t->fired = 0;
}

static int trig_step(struct trig *t, int32_t v, uint32_t i)
{
    int r = edge_step(&t->rise, v), f = edge_step(&t->fall, v), hit = 0;
    if (!t->pulse) {
        hit = t->slope == 0 ? r : t->slope == 1 ? f : (r || f);
    } else {
        int neg = t->slope == 1;
        if ((neg ? r : f) && t->in_pulse) {
            uint32_t w = i - t->start;
            hit = t->longer ? w > t->width : w < t->width;
            t->in_pulse = 0;
        }
        if (neg ? f : r) {
            t->in_pulse = 1;
            t->start = i;
        }
    }
    if (!hit || (t->fired && i - t->last < t->holdoff))
        return 0;
    t->last = i;
    if (t->fired < 2)
        t->fired++;
    return 1;
}

/* First trigger at or after index from and before limit, or -1. With
   holdoff the chain must have fired once before, so a capture that starts
   mid-burst still lines up on the burst's first edge. */
static int find_trigger(unsigned from, unsigned limit, unsigned r)
{
    struct trig t = { 0 };
    trig_config(&t, r);
    for (unsigned i = 0; i < limit; i++)
        if (trig_step(&t, acq_buf[i], i) && i >= from && (!t.holdoff || t.fired >= 2))
            return (int)i;
    return -1;
}

/* Extremes, mean, RMS, duty and midpoint crossings of n samples of
   acq_buf from start, wrapping at ACQ_RING. Edge positions count from
   start. With two or more crossings the mean, RMS and duty cover whole
   cycles only, first to last crossing, so a part cycle at either end does
   not bias them. RMS is from zero, in sixteenths of a count. Duty is the
   share of samples above the midpoint in thousandths, 0 without cycles. */
struct stats { int32_t lo, hi, mean; int edges, first, last; uint32_t rms16, duty; };

#define AT(i) ((int32_t)acq_buf[(start + (i)) & (ACQ_RING - 1u)])

static uint32_t isqrt(uint64_t v)
{
    uint64_t r = 0, bit = 1ull << 62;
    while (bit > v)
        bit >>= 2;
    for (; bit; bit >>= 2) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
    }
    return (uint32_t)r;
}

static void buf_stats(unsigned start, unsigned n, int32_t zero, struct stats *m)
{
    int32_t lo = 4095, hi = 0;
    for (unsigned i = 0; i < n; i++) {
        int32_t v = AT(i);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    m->lo = lo;
    m->hi = hi;

    /* Rising crossings of the midpoint, needing 20 counts of swing. */
    int32_t mid = (lo + hi) / 2;
    struct edge e = { mid, (hi - lo) / 8, 0, 0 };
    m->edges = 0;
    m->first = m->last = -1;
    for (unsigned i = 0; hi - lo >= 20 && i < n; i++) {
        if (edge_step(&e, AT(i))) {
            if (m->first < 0) m->first = (int)i;
            m->last = (int)i;
            m->edges++;
        }
    }

    unsigned a = 0, b = n, above = 0;
    if (m->edges >= 2) {
        a = (unsigned)m->first;
        b = (unsigned)m->last;
    }
    int32_t sum = 0;
    uint64_t sq = 0;
    for (unsigned i = a; i < b; i++) {
        int32_t v = AT(i), d = v - zero;
        sum += v;
        sq += (uint64_t)((int64_t)d * d);
        above += v > mid;
    }
    m->mean = sum / (int32_t)(b - a);
    m->rms16 = isqrt(sq * 256u / (b - a));
    m->duty = m->edges >= 2 ? above * 1000u / (b - a) : 0;
}

/* Frequency in millihertz from two or more crossings, else 0. */
static uint32_t stats_mhz(const struct stats *m, const struct acq_info *info)
{
    if (m->edges < 2)
        return 0;
    return (uint32_t)((uint64_t)(m->edges - 1) * info->timer_hz * 1000u
                      / ((uint64_t)info->ticks * (uint32_t)(m->last - m->first)));
}

static char *fmt_freq(char *p, uint32_t mhz)
{
    if (mhz >= 1000000u)
        return fmt_s(fmt_milli(p, mhz / 1000u, 3), "kHz");
    if (mhz)
        return fmt_s(fmt_milli(p, mhz, 1), "Hz");
    return fmt_s(p, "--");
}

/* Seconds, milliseconds or microseconds with the unit, from nanoseconds. */
static char *fmt_time(char *p, int64_t ns)
{
    if (ns < 0) {
        *p++ = '-';
        ns = -ns;
    }
    if (ns >= 1000000000)
        return fmt_s(fmt_milli(p, (uint32_t)(ns / 1000000), 2), "s");
    if (ns >= 1000000)
        return fmt_s(fmt_milli(p, (uint32_t)(ns / 1000), 2), "ms");
    return fmt_s(fmt_milli(p, (uint32_t)ns, 1), "us");
}

static void draw_cursor_readout(void)
{
    char buf[40], *p;
    int64_t nom = ranges[st.range].nominal_uv;
    int32_t v1 = (int32_t)(cur_v[0] * nom / 10), v2 = (int32_t)(cur_v[1] * nom / 10);
    int64_t ns_per_col = 1000000000000LL / timebases[st.timebase].rate_mhz;
    int64_t dt = (int64_t)(cur_t[1] - cur_t[0]) * ns_per_col;

    fmt_volts(fmt_s(buf, "1:"), v1);
    int x = lcd_text(4, MEAS_Y, buf, cur_color[0], C_BLACK);
    fmt_volts(fmt_s(buf, " 2:"), v2);
    x = lcd_text(x, MEAS_Y, buf, cur_color[1], C_BLACK);
    p = fmt_volts(fmt_s(buf, " dV "), v2 - v1);
    p = fmt_time(fmt_s(p, " dT "), dt);
    if (dt) {
        *p++ = ' ';
        fmt_freq(p, (uint32_t)(1000000000000LL / (dt < 0 ? -dt : dt)));
    }
    unsigned room = (unsigned)(LCD_W - 4 - x) / 6;
    if (room < sizeof buf)
        buf[room] = 0;
    x = lcd_text(x, MEAS_Y, buf, C_WHITE, C_BLACK);
    lcd_fill(x, MEAS_Y, LCD_W - x, 10, C_BLACK);
}

static const char *const meas_labels[MEAS_COUNT] = {
    "Vpp", "Avg", "f", "Max", "Min", "RMS", "Per", "Duty",
};
static const char *const meas_names[MEAS_COUNT] = {
    "Peak to peak", "Average", "Frequency", "Maximum", "Minimum", "RMS",
    "Period", "Duty cycle",
};

const char *scope_meas_name(unsigned m)
{
    return m < MEAS_COUNT ? meas_names[m] : "";
}

/* Per-frame measurements summed until the line next redraws, so it shows
   the mean over MEAS_MS instead of flickering at the frame rate. Voltages
   are in microvolts, frequency in millihertz and duty in thousandths.
   Frequency, period and duty count only frames that held a full cycle. */
static struct {
    int64_t sum[MEAS_COUNT];
    unsigned frames, cycle_frames;
    uint32_t drawn_at;
} meas;

static void meas_reset(void)
{
    for (unsigned i = 0; i < MEAS_COUNT; i++)
        meas.sum[i] = 0;
    meas.frames = meas.cycle_frames = 0;
    meas.drawn_at = g_ms - MEAS_MS;
}

static void draw_measurements(unsigned start, unsigned n, unsigned r)
{
    if (cursors_on()) {
        draw_cursor_readout();
        return;
    }
    int32_t zero = zero_of(r);
    struct stats m;
    buf_stats(start, n, zero, &m);
    meas.sum[MEAS_VPP] += counts_to_uv(m.hi - m.lo, r);
    meas.sum[MEAS_AVG] += counts_to_uv(m.mean - zero, r);
    meas.sum[MEAS_MAX] += counts_to_uv(m.hi - zero, r);
    meas.sum[MEAS_MIN] += counts_to_uv(m.lo - zero, r);
    meas.sum[MEAS_RMS] += counts_to_uv((int32_t)m.rms16, r) / 16;
    uint32_t f = stats_mhz(&m, &cap_info);
    if (f) {
        meas.sum[MEAS_FREQ] += f;
        meas.sum[MEAS_DUTY] += m.duty;
        meas.cycle_frames++;
    }
    meas.frames++;
    if (g_ms - meas.drawn_at < MEAS_MS)
        return;

    /* Cycle measurements show only when most frames found a cycle.
       Voltages round to a hundredth of a division, about one ADC count, so
       the last digit does not claim resolution the ADC lacks. */
    int cycles = meas.cycle_frames * 2u > meas.frames;
    int64_t q = ranges[r].nominal_uv / 100;
    char buf[64], *p = buf;
    for (unsigned k = 0; k < SET_MEAS; k++) {
        unsigned id = g_settings.meas[k] < MEAS_COUNT ? g_settings.meas[k] : k;
        if (k)
            p = fmt_s(p, "  ");
        p = fmt_s(fmt_s(p, meas_labels[id]), " ");
        if (id == MEAS_FREQ || id == MEAS_PERIOD || id == MEAS_DUTY) {
            uint32_t v = cycles ? (uint32_t)(meas.sum[id == MEAS_PERIOD ? MEAS_FREQ : id]
                                             / meas.cycle_frames) : 0;
            if (!v)
                p = fmt_s(p, "--");
            else if (id == MEAS_FREQ)
                p = fmt_freq(p, v);
            else if (id == MEAS_PERIOD)
                p = fmt_time(p, 1000000000000LL / v);
            else
                p = fmt_s(fmt_milli(p, v * 100u, 1), "%");
        } else {
            int64_t v = meas.sum[id] / meas.frames;
            v = (v + (v < 0 ? -q : q) / 2) / q * q;
            p = fmt_volts(p, (int32_t)v);
        }
    }
    fmt_pad(p, buf, 52);
    buf[52] = 0;
    meas_reset();
    meas.drawn_at = g_ms;
    lcd_text(4, MEAS_Y, buf, C_WHITE, C_BLACK);
}

static unsigned capture_len(void)
{
    uint32_t n = timebases[st.timebase].rate_mhz / 1000u * FRAME_MS / 1000u;
    if (n > ACQ_MAX / 2) n = ACQ_MAX / 2;
    if (n < 2u * PLOT_W) n = 2u * PLOT_W;
    return n;
}

static void apply_frontend(void)
{
    acq_stop();
    shown_valid = 0;
    meas_reset();
    afe_select(ranges[st.range].relay, ranges[st.range].mux, st.dc);
    settle_until = g_ms + SETTLE_MS;
}

void scope_afe(unsigned r, unsigned dc)
{
    afe_select(ranges[r].relay, ranges[r].mux, dc);
}

void scope_reselect(void)
{
    apply_frontend();
}

void scope_init(void)
{
    const struct settings *g = &g_settings;
    if (g->range < N_RANGES) st.range = g->range;
    if (g->timebase < N_TIMEBASES) st.timebase = g->timebase;
    st.dc = g->dc != 0;
    st.slope = g->falling <= 2 ? g->falling : 0;
    st.mode = g->trig_mode < TRIG_MODES ? g->trig_mode : TRIG_AUTO;
    st.vpos = (int16_t)clamp(g->vpos, -VPOS_MAX, VPOS_MAX);
    st.trig = (int16_t)clamp(g->trig, -TRIG_MAX, TRIG_MAX);
}

/* Copies the settings worth keeping into g_settings and schedules a save
   when any changed. */
static void remember(void)
{
    struct settings *g = &g_settings;
    if (g->range == st.range && g->timebase == st.timebase && g->dc == st.dc
        && g->falling == st.slope && g->trig_mode == st.mode
        && g->vpos == st.vpos && g->trig == st.trig)
        return;
    g->range = st.range;
    g->timebase = st.timebase;
    g->dc = st.dc;
    g->falling = st.slope;
    g->trig_mode = st.mode;
    g->vpos = st.vpos;
    g->trig = st.trig;
    settings_changed();
}

void scope_enter(void)
{
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    zero_mark_y = trig_mark_y = -1;
    draw_frame();
    gen_restore();
    apply_frontend();
    draw_markers();
    draw_status(shown_state, shown_clipped);
}

void scope_leave(void)
{
    acq_stop();
}

/* Most sensitive range that fits vlo..vhi, in microvolts, within
   AUTO_SPAN_DIV divisions and inside the amplifier's headroom. */
static unsigned pick_range(int32_t vlo, int32_t vhi)
{
    for (unsigned r = 0; r < N_RANGES; r++) {
        int64_t span = (int64_t)vhi - vlo;
        if (span > (int64_t)AUTO_SPAN_DIV * ranges[r].nominal_uv)
            continue;
        int64_t hi_c = (int64_t)vhi * 100 / ranges[r].uv100;
        int64_t lo_c = (int64_t)vlo * 100 / ranges[r].uv100;
        if (hi_c > CLIP_HI - AUTO_MARGIN - zero_of(r)
            || lo_c < CLIP_LO + AUTO_MARGIN - zero_of(r))
            continue;
        return r;
    }
    return N_RANGES - 1;
}

/* One slow and one fast capture on range r, so the extremes cover both a
   long window and fine detail. Returns 1 if either reached a clip. */
static int auto_measure(unsigned r, int32_t *vlo, int32_t *vhi)
{
    struct stats m;
    struct acq_info info;
    int32_t lo = 4095, hi = 0;
    static const uint32_t rates[] = { AUTO_RATE_SLOW, AUTO_RATE_FAST };
    afe_select(ranges[r].relay, ranges[r].mux, st.dc);
    delay_ms(AUTO_SETTLE_MS);
    for (unsigned k = 0; k < 2; k++) {
        acq_capture(rates[k], AUTO_N, &info);
        buf_stats(0, AUTO_N, 0, &m);
        if (m.lo < lo) lo = m.lo;
        if (m.hi > hi) hi = m.hi;
    }
    *vlo = counts_to_uv(lo - zero_of(r), r);
    *vhi = counts_to_uv(hi - zero_of(r), r);
    return hi >= CLIP_HI || lo <= CLIP_LO;
}

/* Sets V/div, position, trigger and time base to show a few cycles of
   the input. Blocks for up to a couple of seconds. */
static void autoset(void)
{
    acq_stop();
    shown_state = "Auto..";
    draw_status(shown_state, 0);

    unsigned r = N_RANGES - 1, best = N_RANGES - 1;
    int32_t vlo = 0, vhi = 0, best_lo = 0, best_hi = 0;
    for (unsigned iter = 0; iter < AUTO_TRIES; iter++) {
        if (auto_measure(r, &vlo, &vhi)) {
            if (r == N_RANGES - 1)
                break;
            r++;
            continue;
        }
        best = r;
        best_lo = vlo;
        best_hi = vhi;
        unsigned want = pick_range(vlo < 0 ? vlo : 0, vhi > 0 ? vhi : 0);
        if (want == r)
            break;
        r = want;
    }
    st.range = (uint8_t)best;
    afe_select(ranges[best].relay, ranges[best].mux, st.dc);
    delay_ms(AUTO_SETTLE_MS);

    /* Centre the span from the signal to 0 V, and trigger mid-signal. */
    int64_t nom = ranges[best].nominal_uv;
    int32_t fit_lo = best_lo < 0 ? best_lo : 0, fit_hi = best_hi > 0 ? best_hi : 0;
    st.vpos = (int16_t)clamp(-(int32_t)((int64_t)(fit_lo + fit_hi) / 2 * DIV / nom),
                             -VPOS_MAX, VPOS_MAX);
    int64_t mid10 = (int64_t)(best_lo + best_hi) * 10 / 2;
    st.trig = (int16_t)clamp((int32_t)((mid10 + (mid10 < 0 ? -nom : nom) / 2) / nom),
                             -TRIG_MAX, TRIG_MAX);
    st.slope = 0;
    st.mode = TRIG_AUTO;
    if (g_settings.trig_pulse) {
        g_settings.trig_pulse = 0;
        settings_changed();
    }

    /* Fastest time base that shows AUTO_CYCLES periods, measured at the
       first rate that sees two or more of them. */
    static const uint32_t freq_rates[] = { 500000u, 25000u, 2500u };
    for (unsigned k = 0; k < 3; k++) {
        struct stats m;
        struct acq_info info;
        acq_capture(freq_rates[k], AUTO_N, &info);
        buf_stats(0, AUTO_N, 0, &m);
        uint32_t mhz = m.edges >= 3 ? stats_mhz(&m, &info) : 0;
        if (!mhz)
            continue;
        unsigned tb = N_TIMEBASES - 1;
        for (unsigned i = 0; i < N_TIMEBASES; i++) {
            /* shown periods = 12 div * 25 samples / rate * f */
            if ((uint64_t)timebases[i].rate_mhz * AUTO_CYCLES
                <= (uint64_t)PLOT_W * mhz) {
                tb = i;
                break;
            }
        }
        st.timebase = (uint8_t)tb;
        break;
    }

    st.run = 1;
    shown_state = "";
    apply_frontend();
    draw_markers();
    draw_status(shown_state, 0);
}

static void handle_buttons(uint32_t held, uint32_t pressed)
{
    /* LEFT and RIGHT move the highlight and UP and DOWN change what it is
       on. OK puts a cursor in edit, where LEFT and RIGHT move its time
       line. Arrows that step a position repeat while held. */
    const uint32_t ud = 1u << BTN_UP | 1u << BTN_DOWN;
    uint32_t rep = 0;
    if (st.focus == FOCUS_LEVEL || st.focus == FOCUS_POS || cursors_on())
        rep |= ud;
    if (editing)
        rep |= 1u << BTN_LEFT | 1u << BTN_RIGHT;
    uint32_t act = pressed;
    if (pressed & rep) {
        repeat_at = g_ms + REPEAT_DELAY_MS;
        hold_since = g_ms;
    }
    else if ((held & rep) && (int32_t)(g_ms - repeat_at) >= 0) {
        act |= held & rep;
        repeat_at = g_ms + REPEAT_MS;
    }
    if (!act)
        return;

    int dir = !!(act & 1u << BTN_UP) - !!(act & 1u << BTN_DOWN);
    int left = !!(act & 1u << BTN_LEFT), right = !!(act & 1u << BTN_RIGHT);
    int frontend = 0, redraw = 0;
    int had_cursors = cursors_on();
    if (had_cursors)
        erase_cursors();

    if (act & 1u << BTN_OK && had_cursors)
        editing = !editing;
    if (!editing && left != right) {
        st.focus = (uint8_t)((st.focus + (right ? 1u : FOCUS_COUNT - 1u)) % FOCUS_COUNT);
        left = right = 0;
    }
    if (act & 1u << BTN_RUN)
        st.run = !st.run;
    if (act & 1u << BTN_AUTO) {
        autoset();
        remember();
        return;
    }

    /* UP raises the value shown. V/div, time base and coupling hold while
       stopped, since the frame on screen was captured with them. */
    int stopped = !st.run;
    switch (st.focus) {
    case FOCUS_VDIV:
        if (dir && !stopped && (unsigned)(st.range + dir) < N_RANGES) {
            st.range = (uint8_t)(st.range + dir);
            frontend = 1;
        }
        break;
    case FOCUS_TIME:
        if (dir && !stopped && (unsigned)(st.timebase + dir) < N_TIMEBASES) {
            st.timebase = (uint8_t)(st.timebase + dir);
            frontend = 1;
        }
        break;
    case FOCUS_COUPLING:
        if (dir && !stopped) { st.dc = !st.dc; frontend = 1; }
        break;
    case FOCUS_SLOPE:
        if (dir)
            st.slope = (uint8_t)(g_settings.trig_pulse ? st.slope != 1
                                 : (st.slope + (dir > 0 ? 1u : 2u)) % 3u);
        break;
    case FOCUS_LEVEL:
        st.trig = (int16_t)clamp(st.trig + dir, -TRIG_MAX, TRIG_MAX);
        break;
    case FOCUS_MODE:
        if (dir) {
            st.mode = (uint8_t)((st.mode + (dir > 0 ? 1u : TRIG_MODES - 1u)) % TRIG_MODES);
            acq_stop();   /* Single captures into the ring, the others one-shot */
        }
        break;
    case FOCUS_POS:
        st.vpos = (int16_t)clamp(st.vpos + 5 * dir, -VPOS_MAX, VPOS_MAX);
        redraw = dir != 0;
        break;
    case FOCUS_CUR1:
    case FOCUS_CUR2: {
        unsigned i = st.focus - FOCUS_CUR1;
        cur_v[i] = (int16_t)clamp(cur_v[i] + dir, -TRIG_MAX, TRIG_MAX);
        int step = g_ms - hold_since >= FAST_AFTER_MS ? 5 : 1;
        cur_t[i] = (int16_t)clamp(cur_t[i] + step * (right - left), 0, PLOT_W - 1);
        break;
    }
    }

    if (frontend)
        apply_frontend();
    if ((redraw || had_cursors) && shown_valid && !acq_running())
        draw_trace(shown_start, shown_from, cap_range);
    else
        draw_cursors();
    if (cursors_on())
        draw_cursor_readout();
    else if (had_cursors)
        lcd_fill(0, MEAS_Y, LCD_W, 10, C_BLACK);
    draw_markers();
    draw_status(shown_state, shown_clipped);
    remember();
}

const char *scope_set(const char *name, int32_t v)
{
    enum { RANGE, TB, DC, SLOPE, LEVEL, MODE, POS, RUN, PROBE, TRIG, PULSE, WIDTH,
           HOLDOFF, NOISE, AXES, MEAS1, MEAS2, MEAS3, N_NAMES };
    static const char *const names[N_NAMES] = {
        "range", "tb", "dc", "slope", "level", "mode", "pos", "run", "probe", "trig",
        "pulse", "width", "holdoff", "noise", "axes", "meas1", "meas2", "meas3",
    };
    static const int16_t top[N_NAMES] = {
        N_RANGES - 1, N_TIMEBASES - 1, 1, 2, TRIG_MAX, TRIG_MODES - 1, VPOS_MAX, 1, 1, 1,
        1, TRIG_TIMES - 1, TRIG_TIMES, 1, 1, MEAS_COUNT - 1, MEAS_COUNT - 1, MEAS_COUNT - 1,
    };
    unsigned i = 0;
    for (; i < N_NAMES; i++) {
        const char *a = names[i], *b = name;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b)
            break;
    }
    if (i == N_NAMES)
        return "names are range tb dc slope level mode pos run probe trig pulse width holdoff noise axes meas1-3 freq duty out";
    int signed_ = i == LEVEL || i == POS;
    if (v > top[i] || v < (signed_ ? -top[i] : 0))
        return "value out of range";
    if ((i == RANGE || i == TB || i == DC) && !st.run)
        return "STOP holds V/div, time and coupling";

    struct settings *g = &g_settings;
    int frontend = 0, redraw = 0;
    switch (i) {
    case RANGE: st.range = (uint8_t)v; frontend = 1; break;
    case TB:    st.timebase = (uint8_t)v; frontend = 1; break;
    case DC:    st.dc = (uint8_t)v; frontend = 1; break;
    case SLOPE: st.slope = (uint8_t)(g->trig_pulse && v == 2 ? 0 : v); break;
    case LEVEL: st.trig = (int16_t)v; break;
    case MODE:  st.mode = (uint8_t)v; acq_stop(); break;
    case POS:   st.vpos = (int16_t)v; redraw = 1; break;
    case RUN:   st.run = (uint8_t)v; break;
    case PROBE: g->probe10 = (uint8_t)v; break;
    case TRIG:
        g->trig_pulse = (uint8_t)v;
        if (v && st.slope == 2)
            st.slope = 0;
        break;
    case PULSE:   g->pulse_longer = (uint8_t)v; break;
    case WIDTH:   g->pulse_width = (uint8_t)v; break;
    case HOLDOFF: g->holdoff = (uint8_t)v; break;
    case NOISE:   g->noise_reject = (uint8_t)v; break;
    case AXES:    g->axis_labels = (uint8_t)v; break;
    default:      g->meas[i - MEAS1] = (uint8_t)v; meas_reset(); break;
    }
    if (i >= PROBE)
        settings_changed();
    if (frontend)
        apply_frontend();
    if (redraw && shown_valid && !acq_running()) {
        erase_cursors();
        draw_trace(shown_start, shown_from, cap_range);
    }
    draw_markers();
    draw_status(shown_state, shown_clipped);
    remember();
    return 0;
}

static int any_clipped(const uint16_t *s, unsigned n)
{
    for (unsigned k = 0; k < n; k++)
        if (s[k] >= CLIP_HI || s[k] <= CLIP_LO)
            return 1;
    return 0;
}

void scope_recall(const struct wave *w, const char *label)
{
    const struct wave_info *i = &w->i;
    st.range = i->range;
    st.timebase = i->timebase;
    st.dc = i->dc != 0;
    st.slope = i->slope <= 2 ? i->slope : 0;
    st.vpos = (int16_t)clamp(i->vpos, -VPOS_MAX, VPOS_MAX);
    st.trig = (int16_t)clamp(i->trig, -TRIG_MAX, TRIG_MAX);
    st.run = 0;
    if (g_settings.probe10 != i->probe10) {
        g_settings.probe10 = i->probe10 != 0;
        settings_changed();
    }
    apply_frontend();

    /* Shift by the zero now in use, so a zero calibration since the save
       leaves the trace where it was. */
    int32_t shift = zero_of(i->range) - i->zero;
    for (unsigned k = 0; k < WAVE_N; k++)
        acq_buf[k] = (uint16_t)clamp(w->s[k] + shift, 0, 4095);
    cap_range = i->range;
    cap_info.ticks = i->ticks;
    cap_info.timer_hz = i->timer_hz;
    shown_start = 0;
    shown_from = i->from;
    shown_valid = 1;
    shown_state = label;
    shown_clipped = (uint8_t)any_clipped(&w->s[i->from], WAVE_N - i->from);

    draw_markers();
    draw_trace(0, shown_from, cap_range);
    meas_reset();
    if (WAVE_N - shown_from >= 2)
        draw_measurements(shown_from, WAVE_N - shown_from, cap_range);
    draw_status(shown_state, shown_clipped);
    remember();
}

static void show_capture(void)
{
    int i = find_trigger(PRE, cap_n - (PLOT_W - PRE), cap_range);

    shown_clipped = 0;
    for (unsigned k = 0; k < cap_n; k++)
        if (acq_buf[k] >= CLIP_HI || acq_buf[k] <= CLIP_LO) {
            shown_clipped = 1;
            break;
        }

    if (i >= 0) {
        shown_state = "Trig'd";
        shown_start = (unsigned)i - PRE;
    } else if (st.mode != TRIG_AUTO) {
        shown_state = "Wait";
        shown_valid = 0;
        draw_status(shown_state, shown_clipped);
        return;
    } else {
        shown_state = "Auto";
        shown_start = 0;
    }
    shown_valid = 1;
    shown_from = 0;
    draw_trace(shown_start, 0, cap_range);
    draw_measurements(0, cap_n, cap_range);
    draw_status(shown_state, shown_clipped);
}

/* Checks new ring samples for the Single trigger. Once PLOT_W - PRE
   samples follow the edge it stops the capture, shows that frame with the
   edge at the centre column, and returns 1. */
static struct trig single_trig;

static int single_scan(void)
{
    if (!trig_seen) {
        /* Skip what the DMA has already overwritten. */
        if (roll_total - scan_total > ACQ_RING - PLOT_W) {
            scan_total = roll_total - (ACQ_RING - PLOT_W);
            trig_reset(&single_trig);
        }
        trig_config(&single_trig, cap_range);
        for (; scan_total < roll_total; scan_total++)
            if (trig_step(&single_trig, acq_buf[scan_total & (ACQ_RING - 1u)], scan_total)) {
                trig_seen = 1;
                trig_at = scan_total++;
                break;
            }
    }
    if (!trig_seen || roll_total - trig_at < PLOT_W - PRE)
        return 0;
    /* The main loop fell behind and the ring overwrote the pre-trigger
       samples. Keep looking. */
    if (roll_total - trig_at + PRE > ACQ_RING - 32u) {
        trig_seen = 0;
        return 0;
    }
    acq_stop();

    shown_from = trig_at < PRE ? PRE - trig_at : 0;
    shown_start = (unsigned)(trig_at - PRE) & (ACQ_RING - 1u);
    shown_valid = 1;
    shown_state = "Trig'd";
    st.run = 0;
    unsigned n = PLOT_W - shown_from, first = shown_start + shown_from;
    shown_clipped = 0;
    for (unsigned i = 0; i < n; i++) {
        uint16_t v = acq_buf[(first + i) & (ACQ_RING - 1u)];
        if (v >= CLIP_HI || v <= CLIP_LO)
            shown_clipped = 1;
    }
    draw_trace(shown_start, shown_from, cap_range);
    meas_reset();
    if (n >= 2)
        draw_measurements(first, n, cap_range);
    draw_status(shown_state, shown_clipped);
    return 1;
}

/* Roll and Single both run one ring capture until STOP, a trigger in
   Single, or a setting change. Roll redraws the newest PLOT_W samples
   every ROLL_FRAME_MS with the latest at the right edge, and outside
   Single has no trigger. */
static void ring_update(void)
{
    int roll = st.timebase >= ROLL_TB;
    if (!acq_running()) {
        if (!st.run || (int32_t)(g_ms - settle_until) < 0)
            return;
        cap_range = st.range;
        roll_total = roll_drawn_total = 0;
        roll_head = 0;
        scan_total = 0;
        trig_seen = 0;
        trig_reset(&single_trig);
        shown_valid = 0;
        acq_start_ring(timebases[st.timebase].rate_mhz, &cap_info);
        roll_read_us = micros();
        shown_state = st.mode == TRIG_SINGLE ? "Wait" : "Roll";
        draw_status(shown_state, 0);
        return;
    }
    if (!st.run) {
        acq_stop();
        return;
    }
    /* The head shows the advance only modulo the ring. A main loop stall
       longer than the ring, 2 ms at 50 us/div, hides whole turns, which the
       time since the last read brings back. */
    unsigned head = acq_ring_head();
    uint32_t now = micros(), us = now - roll_read_us;
    uint32_t step = (head - roll_head) & (ACQ_RING - 1u);
    uint64_t expect = (uint64_t)((int32_t)us < 0 ? 0u : us) * timebases[st.timebase].rate_mhz
                      / 1000000000u;
    if (expect > step + ACQ_RING / 2u)
        step += (uint32_t)((expect - step + ACQ_RING / 2u) / ACQ_RING) * ACQ_RING;
    roll_total += step;
    roll_head = head;
    roll_read_us = now;
    if (st.mode == TRIG_SINGLE && single_scan())
        return;
    if (!roll || roll_total == roll_drawn_total || g_ms - roll_drawn_at < ROLL_FRAME_MS)
        return;
    roll_drawn_at = g_ms;
    roll_drawn_total = roll_total;
    unsigned n = roll_total < PLOT_W ? (unsigned)roll_total : PLOT_W;
    shown_start = (head - PLOT_W) & (ACQ_RING - 1u);
    shown_from = PLOT_W - n;
    shown_valid = 1;
    draw_trace(shown_start, shown_from, cap_range);

    int clipped = 0;
    for (unsigned i = 0; i < n; i++) {
        uint16_t v = acq_buf[(shown_start + shown_from + i) & (ACQ_RING - 1u)];
        if (v >= CLIP_HI || v <= CLIP_LO)
            clipped = 1;
    }
    if (n >= 2)
        draw_measurements(shown_start + shown_from, n, cap_range);
    draw_status(shown_state, clipped);
}

void scope_update(uint32_t held, uint32_t pressed)
{
    handle_buttons(held, pressed);

    if (st.timebase >= ROLL_TB || st.mode == TRIG_SINGLE) {
        ring_update();
        return;
    }
    if (!acq_running()) {
        /* STOP lets a capture in flight finish and show, then holds. */
        if (!st.run || (int32_t)(g_ms - settle_until) < 0)
            return;
        cap_n = capture_len();
        cap_range = st.range;
        shown_valid = 0;
        acq_start(timebases[st.timebase].rate_mhz / 1000u, cap_n, &cap_info);
        return;
    }
    if (!acq_done())
        return;
    acq_stop();
    show_capture();
}
