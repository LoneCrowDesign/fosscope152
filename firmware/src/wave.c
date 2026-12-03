/* Waveform memory. Slots are 512 bytes, two to a flash page, from
   FLASH_WAVES_LO. A record holds the frame's settings and its samples
   packed at 12 bits. Rewriting a used slot erases its page, so put copies
   the other slot's record out and writes it back. */
#include "wave.h"
#include "board.h"
#include "flash.h"
#include "fmt.h"
#include "lcd.h"
#include "scope.h"
#include "settings.h"
#include <stddef.h>

#define MAGIC      0x5657u
#define SLOT_BYTES 512u
#define PACKED     (WAVE_N * 3u / 2u)

#define LIST_Y   54
#define ROW_H    12
#define STATUS_Y (LIST_Y + (int)WAVE_SLOTS * ROW_H + 4)
#define PREV_X   10
#define PREV_Y   172
#define PREV_H   64
#define C_FIELD  RGB(0, 160, 160)

struct rec {
    uint16_t magic, spare;
    struct wave_info i;
    uint8_t packed[PACKED];
    uint16_t check;
};
_Static_assert(sizeof(struct rec) <= SLOT_BYTES, "a record fits its slot");
_Static_assert(sizeof(struct rec) % 2u == 0, "flash writes halfwords");
_Static_assert(FLASH_WAVES_LO + WAVE_SLOTS * SLOT_BYTES == FLASH_SETTINGS_LO,
               "the slots fill the pages below the settings");
_Static_assert(WAVE_N % 2u == 0, "samples pack in pairs");

static uint32_t slot_addr(unsigned slot)
{
    return FLASH_WAVES_LO + slot * SLOT_BYTES;
}

static const struct rec *valid(unsigned slot)
{
    const struct rec *r = (const struct rec *)slot_addr(slot);
    if (r->magic != MAGIC
        || r->check != crc16((const uint8_t *)r, offsetof(struct rec, check)))
        return 0;
    if (r->i.range >= SET_RANGES || r->i.timebase >= SCOPE_TIMEBASES || r->i.from >= WAVE_N)
        return 0;
    return r;
}

int wave_load(unsigned slot, struct wave *w)
{
    const struct rec *r = slot < WAVE_SLOTS ? valid(slot) : 0;
    if (!r)
        return -1;
    w->i = r->i;
    for (unsigned k = 0; k < WAVE_N; k += 2) {
        const uint8_t *p = &r->packed[k / 2u * 3u];
        w->s[k] = (uint16_t)(p[0] | (p[1] & 0xFu) << 8);
        w->s[k + 1] = (uint16_t)(p[1] >> 4 | p[2] << 4);
    }
    return 0;
}

static int erased(uint32_t a, unsigned n)
{
    for (unsigned i = 0; i < n; i += 4)
        if (*(const uint32_t *)(a + i) != 0xFFFFFFFFu)
            return 0;
    return 1;
}

/* Writes r to slot, or leaves it erased when r is 0. */
static int put(unsigned slot, const struct rec *r)
{
    uint32_t a = slot_addr(slot);
    if (slot >= WAVE_SLOTS)
        return -1;
    if (!erased(a, SLOT_BYTES)) {
        const struct rec *keep = valid(slot ^ 1u);
        struct rec copy;
        if (keep)
            copy = *keep;
        if (flash_erase_page(a & ~(FLASH_PAGE - 1u)) != 0)
            return -1;
        if (keep && flash_write(slot_addr(slot ^ 1u), &copy, sizeof copy) != 0)
            return -1;
    }
    return r ? flash_write(a, r, sizeof *r) : 0;
}

int wave_store(unsigned slot, const struct wave *w)
{
    struct rec r = { .magic = MAGIC, .i = w->i };
    for (unsigned k = 0; k < WAVE_N; k += 2) {
        unsigned x = w->s[k] & 0xFFFu, y = w->s[k + 1] & 0xFFFu;
        uint8_t *p = &r.packed[k / 2u * 3u];
        p[0] = (uint8_t)x;
        p[1] = (uint8_t)(x >> 8 | y << 4);
        p[2] = (uint8_t)(y >> 4);
    }
    r.check = crc16((const uint8_t *)&r, offsetof(struct rec, check));
    return put(slot, &r);
}

int wave_clear(unsigned slot)
{
    return put(slot, 0);
}

/* The screen. cur holds the chosen slot's frame when cur_ok. A second
   press of armed replaces or clears it. */
static unsigned sel;
static uint32_t armed;
static struct wave cur;
static int cur_ok;

static void line(int y, const char *s, uint16_t fg, uint16_t bg)
{
    int end = lcd_text(4, y, s, fg, bg);
    lcd_fill(end, y, LCD_W - end, 10, C_BLACK);
}

/* "Slot 3" then s, on the status line. */
static void status(const char *s, uint16_t fg)
{
    char buf[48];
    fmt_s(fmt_u(fmt_s(buf, "Slot "), sel + 1u), s);
    line(STATUS_Y, buf, fg, C_BLACK);
}

static void draw_list(void)
{
    for (unsigned k = 0; k < WAVE_SLOTS; k++) {
        const struct rec *r = valid(k);
        char buf[48], *p = fmt_s(fmt_u(buf, k + 1u), "  ");
        if (r)
            scope_wave_text(p, &r->i);
        else
            fmt_s(p, "empty");
        line(LIST_Y + (int)k * ROW_H, buf, k == sel ? C_BLACK : r ? C_WHITE : C_GREY,
             k == sel ? C_FIELD : C_BLACK);
    }
}

/* The chosen slot's trace at a third of its height, with the division dots. */
static void draw_preview(void)
{
    lcd_fill(PREV_X - 1, PREV_Y - 1, WAVE_N + 2, PREV_H + 2, C_GREY);
    lcd_fill(PREV_X, PREV_Y, WAVE_N, PREV_H, C_BLACK);
    for (int col = 25; col < (int)WAVE_N; col += 25)
        for (int d = 1; d < 8; d++)
            lcd_fill(PREV_X + col, PREV_Y + d * PREV_H / 8, 1, 1, C_GREY);
    cur_ok = wave_load(sel, &cur) == 0;
    if (!cur_ok)
        return;
    int prev = -1;
    for (unsigned k = cur.i.from; k < WAVE_N; k++) {
        int y = scope_wave_row(&cur, k) * PREV_H / SCOPE_PLOT_H;
        int lo = prev < 0 || y < prev ? y : prev, hi = prev > y ? prev : y;
        lcd_fill(PREV_X + (int)k, PREV_Y + lo, 1, hi - lo + 1, C_YELLOW);
        prev = y;
    }
}

static void choose(void)
{
    armed = 0;
    draw_list();
    draw_preview();
    line(STATUS_Y, "", C_BLACK, C_BLACK);
}

void wave_enter(void)
{
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    lcd_text(4, 4, "Waveform memory", C_YELLOW, C_BLACK);
    lcd_text(4, 16, "LEFT/RIGHT choose, RUN saves the last trace", C_GREY, C_BLACK);
    lcd_text(4, 26, "OK shows it, DOWN clears, MODE returns", C_GREY, C_BLACK);
    const struct wave *last = scope_last();
    char buf[48], *p = fmt_s(buf, "Last trace  ");
    if (last)
        scope_wave_text(p, &last->i);
    else
        fmt_s(p, "none since switch-on");
    line(38, buf, C_WHITE, C_BLACK);
    choose();
}

int wave_update(uint32_t pressed)
{
    const uint32_t run = 1u << BTN_RUN, down = 1u << BTN_DOWN;
    if (pressed & 1u << BTN_LEFT && sel > 0) {
        sel--;
        choose();
    }
    if (pressed & 1u << BTN_RIGHT && sel < WAVE_SLOTS - 1u) {
        sel++;
        choose();
    }
    if (pressed & 1u << BTN_OK) {
        if (cur_ok)
            return WAVE_RECALL;
        status(" is empty.", C_GREY);
    }
    if (pressed & run) {
        const struct wave *last = scope_last();
        if (!last) {
            line(STATUS_Y, "No trace to save yet.", C_RED, C_BLACK);
        } else if (cur_ok && armed != run) {
            armed = run;
            status(" holds a trace. RUN again replaces it.", C_YELLOW);
        } else {
            int err = wave_store(sel, last);
            choose();
            if (err)
                status(" not saved, flash write failed.", C_RED);
            else
                status(" saved.", C_GREEN);
        }
    }
    if (pressed & down && cur_ok) {
        if (armed != down) {
            armed = down;
            status(" holds a trace. DOWN again clears it.", C_YELLOW);
        } else {
            int err = wave_clear(sel);
            choose();
            if (err)
                status(" not cleared, flash erase failed.", C_RED);
            else
                status(" cleared.", C_GREEN);
        }
    }
    return 0;
}

void wave_recall(void)
{
    static char label[8];
    fmt_u(fmt_s(label, "Mem "), sel + 1u);
    scope_recall(&cur, label);
}
