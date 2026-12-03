/* Timer-paced block capture of the scope input. */
#ifndef ACQ_H
#define ACQ_H

#include <stdint.h>

#define ACQ_MAX 2048u
#define ACQ_RING 1024u   /* power of two */

struct acq_info {
    uint32_t ticks;          /* timer clocks per sample */
    uint32_t timer_hz;       /* so the rate is timer_hz / ticks */
    uint32_t sample_cycles2; /* ADC sample time in half cycles */
    uint32_t elapsed_us;
};

extern uint16_t acq_buf[ACQ_MAX];

/* Starts filling acq_buf[0..n) at about rate_hz and returns at once, 0 on
   success. acq_done turns true when the buffer is full. acq_stop ends a
   capture early or after it finishes and returns the ADC to software
   triggering for adc_read, so call it before any other ADC use. */
int acq_start(uint32_t rate_hz, unsigned n, struct acq_info *info);
int acq_done(void);

/* Like acq_start but fills acq_buf[0..ACQ_RING) round and round until
   acq_stop. The rate is in millihertz so slow rates can be fractional.
   acq_ring_head is the index the next sample goes to. */
int acq_start_ring(uint32_t rate_mhz, struct acq_info *info);
unsigned acq_ring_head(void);
int acq_running(void);
void acq_stop(void);

/* acq_start, then waits. Returns -1 if the DMA did not finish in time. */
int acq_capture(uint32_t rate_hz, unsigned n, struct acq_info *info);

/* Square wave on the CAL terminal from TIM2 channel 1. hz 0 stops it and
   leaves the terminal low. Returns the frequency actually set, in mHz. */
uint32_t gen_set(uint32_t hz, unsigned duty_pct);

#endif
