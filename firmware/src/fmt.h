/* Number-to-text helpers. Each writes at p, NUL-terminates, and returns the
   end of the text so calls can chain. */
#ifndef FMT_H
#define FMT_H

#include <stdint.h>

char *fmt_s(char *p, const char *s);
char *fmt_u(char *p, uint32_t v);
char *fmt_i(char *p, int32_t v);
char *fmt_hex(char *p, uint32_t v);
char *fmt_milli(char *p, uint32_t v, unsigned decimals);   /* v in thousandths */
char *fmt_col(char *p, int32_t v, unsigned width);         /* right-aligned */
char *fmt_pad(char *p, char *start, unsigned width);       /* space-fill to width */

#endif
