#ifndef SHELL_H
#define SHELL_H

void shell_poll(void);   /* runs any complete command line received over USB */

/* After "stream 1", until the host drops DTR. shell_frame sends a
   "frame <n>" line, then n bytes of a trace frame laid out in
   scope.c, stream_frame. shell_screen records the screen
   main.c just switched to and sends it as "screen <n>", as "stream 1"
   also does. */
int  shell_streaming(void);
void shell_frame(const void *data, unsigned n);
void shell_screen(unsigned screen);

#endif
