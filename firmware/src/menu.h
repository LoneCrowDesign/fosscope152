#ifndef MENU_H
#define MENU_H

#include <stdint.h>

/* Settings page, opened by holding MODE. menu_update returns
   MENU_RANGE_BENCH or MENU_WAVES when the user asks for that screen,
   else 0. */
#define MENU_RANGE_BENCH 1
#define MENU_WAVES       2
void menu_enter(void);
int  menu_update(uint32_t pressed);

/* Measures 0 V on every range in DC then AC with the probe tip on its own
   ground clip, and saves the table. progress, if given, gets each value as
   it is measured. Returns 0 on success or the reason it gave up, and leaves
   the saved table unchanged on failure. Takes about 9 s. */
const char *zero_calibrate(void (*progress)(unsigned dc, unsigned r, unsigned counts));

#endif
