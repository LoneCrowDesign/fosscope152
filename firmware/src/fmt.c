#include "fmt.h"

char *fmt_s(char *p, const char *s)
{
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

char *fmt_u(char *p, uint32_t v)
{
    char tmp[10];
    int n = 0;
    do { tmp[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *p++ = tmp[--n];
    *p = 0;
    return p;
}

char *fmt_i(char *p, int32_t v)
{
    if (v < 0) {
        *p++ = '-';
        return fmt_u(p, (uint32_t)-(v + 1) + 1u);
    }
    return fmt_u(p, (uint32_t)v);
}

char *fmt_hex(char *p, uint32_t v)
{
    *p++ = '0';
    *p++ = 'x';
    for (int sh = 28; sh >= 0; sh -= 4)
        *p++ = "0123456789ABCDEF"[(v >> sh) & 0xFu];
    *p = 0;
    return p;
}

char *fmt_milli(char *p, uint32_t v, unsigned decimals)
{
    p = fmt_u(p, v / 1000u);
    *p++ = '.';
    uint32_t frac = v % 1000u;
    for (unsigned d = 0, div = 100u; d < decimals; d++, div /= 10u)
        *p++ = (char)('0' + frac / div % 10u);
    *p = 0;
    return p;
}

char *fmt_col(char *p, int32_t v, unsigned width)
{
    char tmp[12];
    unsigned n = (unsigned)(fmt_i(tmp, v) - tmp);
    while (n < width--) *p++ = ' ';
    return fmt_s(p, tmp);
}

char *fmt_pad(char *p, char *start, unsigned width)
{
    while ((unsigned)(p - start) < width) *p++ = ' ';
    *p = 0;
    return p;
}
