/* Startup and the screen switch. */
#include "about.h"
#include "acq.h"
#include "board.h"
#include "fmt.h"
#include "lcd.h"
#include "menu.h"
#include "range.h"
#include "scope.h"
#include "settings.h"
#include "splash.h"
#include "gen.h"
#include "shell.h"
#include "usb.h"
#include "version.h"
#include "wave.h"

#define C_MAGENTA RGB(255, 0, 255)

#define POWER_OFF_HOLD_MS 1000u
#define RELEASE_MS        40u
#define MODE_HOLD_MS      800u   /* MODE held this long opens the settings page */

/* A button reads pressed from its first closed sample until it has read
   open for RELEASE_MS, so contact chatter while held is not a new press. */
static uint32_t buttons_debounced(void)
{
    static uint32_t state, closed_at[BTN_COUNT];
    uint32_t raw = buttons_raw();
    for (unsigned i = 0; i < BTN_COUNT; i++) {
        uint32_t bit = 1u << i;
        if (raw & bit) {
            state |= bit;
            closed_at[i] = g_ms;
        } else if ((state & bit) && g_ms - closed_at[i] >= RELEASE_MS) {
            state &= ~bit;
        }
    }
    return state;
}

void fault_report(const uint32_t *frame, uint32_t exc_return)
{
    __asm volatile("cpsid i");
    if (lcd_ready()) {
        char buf[48], *p;
        lcd_fill(0, 0, LCD_W, LCD_H, C_RED);
        lcd_text(8, 8, frame ? "HARD FAULT" : "UNEXPECTED IRQ", C_WHITE, C_RED);
        if (frame) {
            p = fmt_s(buf, "PC ");
            fmt_hex(p, frame[6]);
            lcd_text(8, 24, buf, C_WHITE, C_RED);
            p = fmt_s(buf, "LR ");
            fmt_hex(p, frame[5]);
            lcd_text(8, 38, buf, C_WHITE, C_RED);
            p = fmt_s(buf, "CFSR ");
            fmt_hex(p, SCB_CFSR);
            lcd_text(8, 52, buf, C_WHITE, C_RED);
            p = fmt_s(buf, "BFAR ");
            fmt_hex(p, SCB_BFAR);
            lcd_text(8, 66, buf, C_WHITE, C_RED);
            p = fmt_s(buf, "EXC_RETURN ");
            fmt_hex(p, exc_return);
            lcd_text(8, 80, buf, C_WHITE, C_RED);
        }
        lcd_text(8, 108, "Press POWER to switch off", C_WHITE, C_RED);
        /* Interrupts are off, so poll the pin. Wait for a release first in
           case POWER is still down from switch-on. */
        while (!gpio_get(GPIOC, PIN_BTN_POWER)) { }
        while (gpio_get(GPIOC, PIN_BTN_POWER)) { }
    }
    power_release();
    for (;;) { }
}

/* Bars across a magenta screen, drawn before lcd_init clears it. If startup
   hangs, the number of bars shows the last step that finished. */
static void stage(int n)
{
    lcd_fill(20 + n * 40, 100, 30, 40, C_WHITE);
}

int main(void)
{
    power_hold();
    lcd_bus_init();
    lcd_fill(0, 0, LCD_W, LCD_H, C_MAGENTA);
    peripherals_reset();
    lcd_bus_init();
    stage(0);
    clock_init();
    stage(1);
    systick_init();
    __asm volatile("cpsie i");
    stage(2);
    gpio_init();
    stage(3);
    delay_ms(300);
    stage(4);
    lcd_init();
    adc_init();
    if (g_clock_from_hse)
        usb_init();
    splash();
    settings_load();
    scope_init();
    scope_enter();

    /* A short MODE press steps through the screens up to SCREEN_COUNT. The
       settings page sits outside that cycle and opens on a MODE hold. The
       range bench and waveform memory open from it and return to it. */
    enum {
        SCREEN_SCOPE, SCREEN_GEN, SCREEN_ABOUT, SCREEN_COUNT,
        SCREEN_MENU, SCREEN_RANGE, SCREEN_WAVES,
    } screen = SCREEN_SCOPE;
    uint32_t last_buttons = buttons_raw(), power_armed = 0, power_down_at = 0;   /* a button that skipped the splash is not a press */
    uint32_t mode_down_at = 0, mode_held = 0;
    const uint32_t mode = 1u << BTN_MODE;

    for (;;) {
        uint32_t b = buttons_debounced();
        uint32_t pressed = b & ~last_buttons;
        uint32_t released = last_buttons & ~b;
        last_buttons = b;

        /* The user still holds POWER from switch-on, so arm only after a release. */
        if (!(b & 1u << BTN_POWER)) {
            power_armed = 1;
            power_down_at = 0;
        } else if (power_armed) {
            if (!power_down_at)
                power_down_at = g_ms ? g_ms : 1;
            else if (g_ms - power_down_at >= POWER_OFF_HOLD_MS) {
                lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
                lcd_text(110, 115, "Release POWER", C_WHITE, C_BLACK);
                if (settings_pending())
                    settings_save();
                power_release();
                for (;;) { }
            }
        }

        shell_poll();
        settings_poll();

        /* MODE acts on release when short, so a hold can mean something else. */
        int next = -1;
        if (pressed & mode) {
            mode_down_at = g_ms;
            mode_held = 0;
        }
        if ((b & mode) && !mode_held && g_ms - mode_down_at >= MODE_HOLD_MS) {
            mode_held = 1;
            if (screen != SCREEN_MENU)
                next = SCREEN_MENU;
        }
        if ((released & mode) && !mode_held)
            next = screen == SCREEN_MENU ? SCREEN_SCOPE
                 : screen > SCREEN_MENU ? SCREEN_MENU : (screen + 1) % SCREEN_COUNT;
        if (screen == SCREEN_MENU) {
            int m = menu_update(pressed);
            if (m == MENU_RANGE_BENCH) next = SCREEN_RANGE;
            if (m == MENU_WAVES) next = SCREEN_WAVES;
        }
        int recall = screen == SCREEN_WAVES && wave_update(pressed) == WAVE_RECALL;
        if (recall)
            next = SCREEN_SCOPE;
        if (next >= 0) {
            if (screen == SCREEN_SCOPE)
                scope_leave();
            screen = next;
            shell_screen(screen);
            if (screen == SCREEN_SCOPE) {
                scope_enter();
                if (recall)
                    wave_recall();
            } else if (screen == SCREEN_GEN)
                gen_enter();
            else if (screen == SCREEN_ABOUT)
                about_enter();
            else if (screen == SCREEN_RANGE)
                range_enter();
            else if (screen == SCREEN_WAVES)
                wave_enter();
            else
                menu_enter();
            continue;
        }
        if (screen == SCREEN_SCOPE)
            scope_update(b, pressed);
        else if (screen == SCREEN_GEN)
            gen_update(b, pressed);
        else if (screen == SCREEN_RANGE)
            range_update(pressed);
        else if (screen == SCREEN_ABOUT)
            about_update();
    }
}
