/* Settings and the zero table, kept across power-off in flash. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>

#define SET_RANGES 11u
#define SET_MEAS   3u
#define SET_ZERO_NOMINAL 2082   /* ADC counts at 0 V before zero calibration */

struct settings {
    uint8_t range, timebase, dc, falling, trig_mode, probe10;   /* trig_mode 0 Auto, 1 Norm, 2 Single */
    int16_t vpos, trig;
    uint16_t zero[2][SET_RANGES];   /* ADC counts at 0 V by [dc][range], 0 = not measured */
    uint8_t meas[SET_MEAS];         /* what each bottom-line slot shows, enum meas in scope.h */
    /* falling above is the slope, 0 rising, 1 falling, 2 either. The
       times index scope_trig_time, and holdoff 0 is off. */
    uint8_t trig_pulse, pulse_longer, pulse_width, holdoff, noise_reject;
    uint8_t gen_on, gen_duty;       /* CAL square wave, duty in percent */
    uint32_t gen_hz;
    uint8_t axis_labels;            /* volts and time printed on the plot */
};

extern struct settings g_settings;

/* Loads the newest valid record, or defaults when there is none. Returns 1
   if a record was found. */
int settings_load(void);

/* settings_changed schedules a save SAVE_DELAY_MS after the last call, which
   settings_poll carries out from the main loop. settings_save writes at
   once and returns 0 on success. */
void settings_changed(void);
void settings_poll(void);
int settings_save(void);
int settings_pending(void);

#endif
