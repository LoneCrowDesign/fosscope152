#ifndef LCD_DRIVER_H
#define LCD_DRIVER_H

#include <stdint.h>
#include "font.h"

#define LCD_W 320
#define LCD_H 240

#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define C_BLACK  RGB(0, 0, 0)
#define C_WHITE  RGB(255, 255, 255)
#define C_RED    RGB(255, 0, 0)
#define C_GREEN  RGB(0, 255, 0)
#define C_BLUE   RGB(0, 0, 255)
#define C_YELLOW RGB(255, 255, 0)
#define C_CYAN   RGB(0, 255, 255)
#define C_GREY   RGB(96, 96, 96)

void lcd_bus_init(void);
void lcd_init(void);
void lcd_backlight(int on);
void lcd_fill(int x, int y, int w, int h, uint16_t color);
int  lcd_text(int x, int y, const char *s, uint16_t fg, uint16_t bg);
int  lcd_text_scaled(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg);
int  lcd_ready(void);
void lcd_read_row(int y, uint16_t *out);   /* LCD_W pixels as drawn */

#endif
