/* Waveform memory, eight trace frames kept in flash across power-off and
   firmware updates. */
#ifndef WAVE_H
#define WAVE_H

#include <stdint.h>

#define WAVE_N     300u   /* samples, one per plot column */
#define WAVE_SLOTS 8u

/* The settings the trace screen drew a frame with. */
struct wave_info {
    uint8_t range, timebase, dc, slope, probe10, spare;
    uint16_t from;              /* first sample with data, nonzero for a part-filled roll */
    uint16_t zero;              /* ADC counts at 0 V when captured */
    int16_t vpos, trig;
    uint32_t ticks, timer_hz;   /* sample period, as in struct acq_info */
};

struct wave {
    struct wave_info i;
    uint16_t s[WAVE_N];         /* ADC counts */
};

/* wave_load returns 0 and fills w if the slot holds a frame, else -1.
   wave_store and wave_clear return 0 or -1 on a flash failure. */
int wave_load(unsigned slot, struct wave *w);
int wave_store(unsigned slot, const struct wave *w);
int wave_clear(unsigned slot);

/* Waveform memory screen, opened from the settings page. wave_update
   returns WAVE_RECALL when the user asks to see the chosen slot, and
   wave_recall shows it on the trace screen after scope_enter. */
#define WAVE_RECALL 1
void wave_enter(void);
int  wave_update(uint32_t pressed);
void wave_recall(void);

#endif
