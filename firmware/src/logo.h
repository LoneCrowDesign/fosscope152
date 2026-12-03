/* Run-length bitmaps, see tools/genlogo.py for the format. */
#ifndef LOGO_H
#define LOGO_H

#include <stdint.h>

struct logo { uint16_t w, h, n; const uint8_t *runs; };

extern const struct logo logo, logo_small;

/* Draws l with its top left at x, y, lit pixels in fg. Unlit pixels are
   left as they are. */
void logo_draw(const struct logo *l, int x, int y, uint16_t fg);

#endif
