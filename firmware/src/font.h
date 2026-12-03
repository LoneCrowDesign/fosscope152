#ifndef FONT_H
#define FONT_H

/* Fixed-width bitmap font, one byte per glyph row, MSB is the leftmost pixel. */
struct font {
    unsigned char w, h, first, last;
    const unsigned char *rows;
};

extern const struct font font_6x10;

#endif
