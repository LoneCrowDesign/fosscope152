/* Boot screen, the inverted Lone Crow logo, the copyright and the firmware version. */
#include "splash.h"
#include "board.h"
#include "lcd.h"
#include "logo.h"
#include "version.h"

#define SPLASH_MS 3000u

void logo_draw(const struct logo *l, int x, int y, uint16_t fg)
{
    unsigned pos = 0;
    for (unsigned i = 0; i < l->n; i++) {
        unsigned len = l->runs[i];
        while (len) {
            unsigned col = pos % l->w, n = l->w - col;
            if (n > len)
                n = len;
            if (i & 1u)
                lcd_fill(x + (int)col, y + (int)(pos / l->w), (int)n, 1, fg);
            pos += n;
            len -= n;
        }
    }
}

void splash(void)
{
    static const char *const lines[] = { "(c) Lone Crow Design", "Fosscope " FW_VERSION };
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    logo_draw(&logo, (LCD_W - logo.w) / 2, 16, C_WHITE);
    for (unsigned i = 0; i < 2; i++) {
        unsigned n = 0;
        while (lines[i][n])
            n++;
        lcd_text((LCD_W - (int)n * 6) / 2, 16 + logo.h + 10 + (int)i * 16, lines[i],
                 i ? C_GREY : C_WHITE, C_BLACK);
    }

    /* POWER is still held from switch-on, so only the other buttons skip. */
    uint32_t until = g_ms + SPLASH_MS;
    while ((int32_t)(g_ms - until) < 0)
        if (buttons_raw() & ~(1u << BTN_POWER))
            break;
}
