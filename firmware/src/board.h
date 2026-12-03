/* DSO-152 pin map. Evidence for each pin is in docs/hardware-map.md. */
#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>
#include "regs.h"

/* GPIOA */
#define PIN_GEN       0   /* TIM2_CH1 generator and calibration output */
#define PIN_ADC_IN    1   /* scope input, ADC channel 1 */
#define PIN_RELAY     2   /* 1 = 10x attenuator relay on */
#define PIN_ACDC      3   /* 1 = DC coupling */
#define PIN_MUX_A     4   /* 74AC4051 address, B = 5, C = 6 */
#define PIN_VBAT      7   /* battery through a 1/2 divider, ADC channel 7 */
#define PIN_LCD_RST   8
#define PIN_BTN_DOWN  9
#define PIN_BTN_RUN   10
#define PIN_LCD_CS    15

/* GPIOC */
#define PIN_BTN_LEFT  3
#define PIN_BTN_OK    4
#define PIN_BTN_RIGHT 5
#define PIN_BTN_UP    6
#define PIN_BTN_MODE  7
#define PIN_BTN_AUTO  8
#define PIN_LCD_BL    9   /* 0 = backlight on */
#define PIN_PWR_HOLD  10  /* 1 = keep the battery switch on */
#define PIN_BTN_POWER 11
#define PIN_LCD_RS    13
#define PIN_LCD_WR    14
#define PIN_LCD_RD    15

#define ADC_CH_INPUT  1
#define ADC_CH_VBAT   7
#define ADC_CH_VREFINT 17
#define VREFINT_MV    1200u   /* typical, not calibrated per chip */

enum button {
    BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_OK,
    BTN_MODE, BTN_AUTO, BTN_RUN, BTN_POWER, BTN_COUNT
};

extern volatile uint32_t g_ms;
extern uint32_t g_sysclk_hz;
extern int g_clock_from_hse;

void power_hold(void);
void power_release(void);
void clock_init(void);
void peripherals_reset(void);
void gpio_init(void);
void systick_init(void);
void delay_ms(uint32_t ms);
uint32_t micros(void);               /* wraps after about 71 minutes */
uint32_t buttons_raw(void);          /* bit n set = button n pressed */
/* Holds the buttons in mask down for ms, on top of the real ones, so
   buttons_raw reports them as if pressed. */
void buttons_virtual(uint32_t mask, uint32_t ms);
void adc_init(void);
uint16_t adc_read(unsigned channel);
uint16_t adc_read_avg(unsigned channel, unsigned n);
uint32_t adc_vdda_mv(void);
void afe_select(unsigned relay, unsigned mux, unsigned dc);

#endif
