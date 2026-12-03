# USB serial commands

With the scope on and USB connected, fosscope enumerates as a CDC serial port, USB ID 1209:0001, product "DSO-152 fosscope". The port takes one program at a time, so close the web app before using the shell.

USB ties the probe ground to the PC's ground. [Safety and limits](../README.md#safety-and-limits) covers grounding, input limits and the CAL pin.

## Using scope.py

`firmware/tools/scope.py` finds the port by its USB ID and needs only the Python standard library. Run it from `firmware/`.

```bash
python3 tools/scope.py stat               # run one command and print the reply
python3 tools/scope.py                    # interactive, one command per line, Ctrl-D quits
python3 tools/scope.py shot [file.png]    # save the screen as a PNG
python3 tools/scope.py speed [kbytes]     # measure throughput
python3 tools/scope.py --port /dev/ttyACM1 stat
```

`shot` names the file by the time unless you give a name, and takes about 0.6 s. `speed` defaults to 1024 KiB and reports KiB/s, about 498 on Linux. The script exits with status 1 when the scope answers `err`.

Any serial terminal works too. Send a command as one line ending in CR or LF.

## Replies

Every reply ends with a line holding `ok`, or `err` and a reason. Lines before it carry the command's output, mostly as `name value` pairs. A line longer than 95 characters returns `err line too long`.

Numbers are decimal, or hex with a `0x` prefix.

## Commands

### Status

- **`ver`** Firmware version.
- **`stat`** System clock in MHz, whether the crystal started, uptime, VDDA and battery in mV, raw button bits, and USB reset, setup, error and dropped-byte counters.

### Input and front end

- **`adc <ch> [n]`** Sum of n raw reads of ADC channel 0 to 17, n up to 4096. Channel 1 is the scope input, 7 the battery divider and 17 the internal reference.
- **`afe <relay> <mux> <dc>`** Set the front end directly. Relay 1 switches in the attenuator, mux 0 to 7 picks the ladder tap, and dc 1 selects DC coupling. Mux 6 grounds the amplifier input. [hardware-map.md](hardware-map.md#analog-front-end) has the full range table.
- **`dump [n]`** n back-to-back raw reads of the input, default 256, up to 2048, with the elapsed time.
- **`cap <rate_hz> [n]`** Timer-paced capture of n samples, default 1024, up to 2048, at up to 857 kS/s. The reply gives the timer clock, ticks per sample, the exact rate used, the ADC sample time and the elapsed time, then the samples 16 to a line.

Commands that use the ADC stop the trace screen's capture first, and the screen starts a new one afterwards.

### Generator and CAL terminal

- **`gen <hz> [duty]`** Square wave on CAL, duty 0 to 100, default 50. `gen 0` stops it. The reply gives the actual frequency in mHz. This doesn't change the saved generator setting.
- **`cal <0|1>`** Stop the generator and hold CAL low or high.

### Settings and buttons

- **`key <button> [ms]`** Press up, down, left, right, ok, mode, auto or run, held for 50 ms unless given 1 to 5000 ms. POWER isn't available.
- **`set <name> <value>`** Change a setting by name, as if from the buttons. An unknown name lists the valid ones.

The trace screen must be showing for these `set` names.

| Name | Values |
| --- | --- |
| `range` | 0 to 10, from 10 mV/div to 20 V/div in 1-2-5 steps |
| `tb` | 0 to 16, from 50 µs/div to 10 s/div in 1-2-5 steps |
| `dc` | 0 AC, 1 DC |
| `run` | 0 stop, 1 run |
| `mode` | 0 Auto, 1 Norm, 2 Sngl |
| `slope` | 0 rising, 1 falling, 2 either |
| `level` | Trigger level in tenths of a division, −160 to 160 |
| `pos` | Zero line in pixels above centre, 25 to a division, −400 to 400 |
| `trig` | 0 edge, 1 pulse width |
| `pulse` | 0 shorter than, 1 longer than |
| `width` | 0 to 17, from 2 µs to 1 s in 1-2-5 steps |
| `holdoff` | 0 off, 1 to 18 for 2 µs to 1 s in 1-2-5 steps |
| `noise` | 0 off, 1 noise reject on |
| `probe` | 0 ×1, 1 ×10 |
| `axes` | 0 axis labels off, 1 on |
| `meas1`, `meas2`, `meas3` | 0 Vpp, 1 average, 2 frequency, 3 maximum, 4 minimum, 5 RMS, 6 period, 7 duty |

While stopped, `range`, `tb` and `dc` return an error, as the buttons hold them.

The generator names work from the trace or generator screen and reply with all three values and the actual frequency in mHz. The scope saves them with its other settings.

| Name | Values |
| --- | --- |
| `freq` | 1 to 1000000 Hz |
| `duty` | 1 to 99 % |
| `out` | 0 off, 1 on |

### Calibration

- **`zerocal`** Measure and save every range's zero in DC and AC, with the probe tip on its own ground clip. It prints each zero as it goes and returns an error without saving if the input is noisy or a zero is far from nominal.
- **`zerocal show`** Print the stored zero table, one `dc` or `ac` line per range with its counts.

### Memory

- **`peek <addr> [words]`** Read up to 64 32-bit words from a word-aligned address in flash, system memory, RAM, peripherals or the system control space.
- **`poke <addr> <value>`** Write one 32-bit word to RAM, a peripheral or the system control space. It refuses flash and the flash controller.

### Screen and stream

- **`shot`** Send the screen as a `shot <w> <h> <bytes>` line, then the pixels as little-endian RGB565, row by row from the top left. Use `scope.py shot` to get a PNG.
- **`stream <0|1>`** Start or stop the frame stream that drives the web app. See [Frame stream](#frame-stream).
- **`spew <kbytes>`** Send 1 to 10240 KiB of filler and report the time taken. `scope.py speed` wraps it.

### Firmware update

- **`boot`** Reset into the stock bootloader's upgrade mode, ready for `make flash`. The scope switches off, and the next POWER press opens the upgrade screen.

`boot` zeroes the upper half of fosscope's stack pointer at 0x08003C02, so the bootloader rejects the image and stays in upgrade mode until the next flash rewrites it. The shell writes no other flash. Saved waveforms and settings use their own pages from 0x0800E400 to 0x0800FBFF, which `src/flash.c` keeps to and firmware updates leave in place.

## Frame stream

`stream 1` sends a `screen <n>` line straight away and on every screen change. The screen numbers are 0 trace, 1 generator, 2 About, 4 settings, 5 range bench and 6 waveform memory.

On the trace screen it also sends a frame each time the status line redraws, as a `frame <n>` line followed by n bytes. `stream_frame` in `firmware/src/scope.c` sets the layout. It starts with a version byte and the trace settings, holds the 300 samples of the frame, and ends with the generator setting. A frame goes out whole or not at all, so a slow reader loses whole frames.

The stream stops on `stream 0`, when the host drops DTR, or when the port closes.
