#ifndef SCOPE_H
#define SCOPE_H

#include <stdint.h>

/* scope_init takes the saved settings, once after settings_load. */
void scope_init(void);
void scope_enter(void);
void scope_leave(void);
void scope_update(uint32_t held, uint32_t pressed);

/* Selects range r of the scope's table, dc 1 for DC coupling. */
void scope_afe(unsigned r, unsigned dc);

/* Puts the front end back to the scope's own range after something else
   switched it. */
void scope_reselect(void);

enum meas {
    MEAS_VPP, MEAS_AVG, MEAS_FREQ, MEAS_MAX, MEAS_MIN, MEAS_RMS, MEAS_PERIOD, MEAS_DUTY,
    MEAS_COUNT
};

/* Sets one trace screen value by name as its button or settings row
   would, for the shell's set command. Returns 0, or why it refused. */
const char *scope_set(const char *name, int32_t v);

/* Pulse width or holdoff i in nanoseconds, i < TRIG_TIMES. */
#define TRIG_TIMES 18u
uint32_t scope_trig_time(unsigned i);

/* Full name of measurement m, for the settings page. */
const char *scope_meas_name(unsigned m);

#define SCOPE_TIMEBASES 17u
#define SCOPE_PLOT_H    200

struct wave;
struct wave_info;

/* The frame the trace screen drew last, or 0 if none since switch-on. */
const struct wave *scope_last(void);

/* Stops the trace and shows w with its settings, label in place of the
   trigger state. label must outlive the screen. Call after scope_enter. */
void scope_recall(const struct wave *w, const char *label);

/* V/div, time base and coupling, as 2V 1ms DC. */
char *scope_wave_text(char *p, const struct wave_info *i);

/* Plot row of sample k of w, 0 at the top, below SCOPE_PLOT_H. */
int scope_wave_row(const struct wave *w, unsigned k);

#endif
