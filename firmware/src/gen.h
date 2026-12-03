#ifndef GEN_H
#define GEN_H

#include <stdint.h>

void gen_enter(void);
void gen_update(uint32_t held, uint32_t pressed);

/* Puts the saved generator setting back on the CAL terminal, for screens
   that keep it running. */
void gen_restore(void);

/* Sets "freq" in Hz, "duty" in percent or "out" 0 or 1 for the shell's
   set command, redrawing the screen when shown. Returns 0 or an error. */
const char *gen_put(const char *name, uint32_t v, int shown);

/* Frequency the timer makes in millihertz, 0 while the output is off. */
uint32_t gen_actual_mhz(void);

#endif
