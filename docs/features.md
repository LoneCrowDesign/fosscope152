# Features and Functionality

Fosscope152 features and gaps. Major improvements are a web interface connected to USB serial, better calibration, access to advanced settings, and more intuitive interfaces.

## Major improvements

- **Web Bench** Provides a local browser interface for scope control, advanced charting, configuration and data capture.
- **USB Serial** Adds a serial shell for live data streaming, status, screenshots, and device control.
- **Refined Calibration** Calibrated ranges from 10 mV to 20 V, improved zeroing per band, configurable triggers with holdoff and noise reject, and more.
- **Signal Generator** A square-wave generator on the CAL terminal from 1 Hz to 1 MHz, eight waveform slots in flash.
- **Improved Onboard Control** Access to advanced settings and configurations, as well as live status and raw data feedback.

## Web console

`web/` mirrors the scope live over USB and drives it from a browser. Serve it with `python3 web/serve.py` from the repo root and open <http://localhost:8017> in Chrome, Chromium or Edge.

- **Live control** Full device control without using hardware buttons. Sets trace and generator settings directly and emulates button presses
- **Zoom and cursors** Allows variable zoom/pan during a trace with cursors
- **Measurements** Shows a variety of realtime measurements with configurable statistics
- **Spectrum** Shows the frequency spectrum of the trace
- **Frame history** Keeps up to 30 minutes of frames with a linked trend, histogram and flags. Cursors can be modified on any frame in the history without affecting live capture
- **Frequency response** Sweeps the generator across a range of frequencies and plots the circuit's response
- **Mask test** Compares the trace against a reference with a pass or fail mask, and can stop the scope on a failure
- **Deep captures** Captures 2048 samples in one block
- **Export and sessions** Exports traces as CSV or JSON blob similar to a pcap. Sessions save to a file and load back without needing the scope attached

## USB control

- **USB serial shell** Adds a CDC serial port and takes commands for status, raw ADC reads, front-end switching, block captures, the generator, memory peek and poke, button presses, trace settings, a live frame stream and a throughput test. Call it through `firmware/tools/scope.py`
- **Screenshots** `scope.py shot` reads the panel's memory over USB and saves the screen as a PNG
- **Waveform capture** `cap <rate> [n]` returns up to 2048 raw samples at any rate up to 857 kS/s, along with the exact rate used
- **Easy flashing** `make flash` sends the `boot` command, so updating does not require a multibutton finger dance. 

## On-device interfaces

- **Controls** Single gesture language for buttons. LEFT and RIGHT move the cursor, OK selects or enters, UP and DOWN change the selected value
- **Settings page** Holding MODE opens settings from any screen. You can modify the measurement choices, probe setting, zero calibration and the zero table. A short MODE press returns to the prior screen
- **Trace display** Configurable triggers, cursors, axis labels, divisions, and positioning
- **Over-range flag** CLIP shows when any sample reaches the amplifier clip or the ADC floor
- **Triggers** Set triggers for edges (rising, falling or both) or pulse widths, and set holdoff and noise reject
- **Single capture** Single scans a continuous capture for the edge and freezes with the edge at the centre column
- **Roll mode** From 100 ms/div the trace rolls in Auto or Norm
- **Vertical** Ranges run from 10 mV to 20 V per division
- **×10 probe** Rescales labels and measurements and persists across power-off
- **Measurements** Choose which values you want always visible in the footer from (peak to peak, average, frequency, maximum, minimum, RMS, period or duty cycle)
- **Cursors** Two cursors with readouts for levels, ΔV, ΔT and 1/ΔT
- **Autoset** AUTO picks the most sensitive range that fits the signal and 0 V in six divisions without clipping, centres the trace, triggers mid-signal and picks the fastest timebase that shows two cycles. It finds frequencies down to about 7 Hz and leaves coupling as set
- **Signal generator** Set a square wave on the CAL terminal from 1 Hz to 1 MHz at 1 % to 99 % duty. It keeps running on the trace screen, and the settings persist across power-off
- **Waveform memory** Eight onboard screenshots can save to flash along with their settings, and recall onto the trace screen for cursors and measurements
- **Saved settings** Range, timebase, coupling, trigger edge, trigger level, vertical position and Auto or Norm restore at power-on
- **Status screens** The About screen shows the battery voltage and raw values, crash codes are displayed onscreen if a fault is detected

## Calibration and accuracy

- **Per-unit range gain** The trace, trigger, cursors and measurements scale by the gain measured for each range on your unit
- **Range bench** A screen that steps the CAL terminal through every range and reports each range's real scale
- **Zero calibration** Opens from the settings page or the `zerocal` shell command. It averages 1000 samples per range and switches the coupling relay for the AC pass
- **Trigger accuracy** The trigger arms on a sample 2 px past the level and fires on the crossing, so it catches slow edges at any slope and ignores small noise
- **Timebase accuracy** The 72 MHz timer sets every sample rate. Captures of the generator count its period to the sample from 10 kS/s to 857 kS/s
- **Measurement averaging** Each reading is the mean over the last 250 ms. The average covers whole cycles once a capture holds two or more, and voltages round to a hundredth of a division. Frequency counts every crossing in the capture and shows -- unless most frames found a period
- **In-spec clocks** The CPU runs at 72 MHz and the ADC at 12 MHz. This is below OEM advertised, but it eliminates interpolated values and estimation. You can set the clock back up to 80 MHz if you want

## Untested for Longevity

- **Flash wear** Each settings save appends to the next free 64-byte slot across two pages, so a page erase happens once every 16 saves

## Fixed Bugs Found in OEM

- Trigger window wraps past the end of the record in Auto rising, Normal and Single ([oem-decompilation.md](oem-decompilation.md#2-trigger))
- Range 7 trigger uses 4 counts/px while its trace uses 3.2
- Ranges 0 and 1 are drawn at 12.5 and 25 mV/div under 10 and 20 mV labels
- Four timebases off by 20 %, and integer sample rate breaks Fre and Cyc at slow timebases
- Frequency average includes zeros from frames without a full period
- Measurement resolution. `X / table` truncates to 10 mV before the probe ×10, so steps are 10 mV on ×1 and 100 mV on ×10. On the 10 mV range one step is 0.8 div
- Values between −1 V and 0 V print without the minus sign, since the integer part is 0
- Autoset settle table has only 9 entries but is indexed up to 11
- MODE out of Auto clamps the timebase index without reprogramming TIM1
- Calibration does not drive PA3 for the second coupling and wipes its own settings record via the legacy writer
- Every UI change erases the settings page about 525 ms later. Calibration erases it twice
- The trigger has no hysteresis. The two-sample strict test rejects slow edges and accepts any noise step of 2 px
- With STOP, changing V/div rescales the measurement text but not the frozen trace