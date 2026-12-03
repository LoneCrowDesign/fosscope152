# Basic instructions

Installing fosscope, running the scope from its buttons, and driving it from the web app. [features.md](features.md) lists what each feature does, and [Safety and limits](../README.md#safety-and-limits) covers grounding, input limits and the CAL pin.

## Quick start

### Install

Building needs `arm-none-eabi-gcc` and Python 3. Run these from `firmware/`.

1. **Build** Run `make`. It writes `build/fosscope.bin`.
2. **Enter the bootloader** If fosscope is already running with USB connected, skip this step, because `make flash` does it. Otherwise hold OK and press POWER. The scope shows its upgrade screen, and a drive labelled DSO BOOT appears on USB.
3. **Flash** Run `make flash` and press POWER when it asks. It copies the image to the drive and waits for the bootloader to take it.
4. **Start** The scope switches off once the bootloader writes the image. Press POWER to start fosscope.

To go back to stock, download `DSO152_APP_V0.1.bin` from FNIRSI's [manuals and firmware page](https://www.fnirsi.com/pages/manuals-firmwares?category=digital-oscilloscope), enter the bootloader and run `python3 tools/flash.py path/to/DSO152_APP_V0.1.bin`. [flashing.md](flashing.md) has the full procedure and failure signs.

### First use

1. **Switch on** Press POWER. The Lone Crow logo and version show for 3 s. Any button but POWER skips them.
2. **Zero calibration** Clip the probe tip to its own ground clip, hold MODE to open the settings page, and run zero calibration.
3. **Check the probe** Touch the probe tip to the CAL terminal and press AUTO. The trace shows the generator's 1 kHz square wave.

## On-device operation

### Screens and power

A short MODE press cycles through the trace screen, the signal generator and the About screen, acting on release. Holding MODE for 0.8 s opens the settings page from any screen. Hold POWER for 1 s to switch off.

The scope saves V/div, time base, coupling, position and trigger settings 2 s after the last button press, or at switch-off if that comes first, and restores them at power-on.

### Reading the trace screen

The trace plots 12 by 8 divisions with the trigger at the centre column. It covers 10 mV to 20 V per division and 50 µs to 10 s per division.

- **Top line** Run state, V/div, time base, coupling, the trigger, and CLIP when a sample reaches the amplifier clip or the ADC floor.
- **Trigger readout** `/` for a rising edge, `\` for falling, `/\` for either, or P+ and P- for a positive or negative pulse width. The level, the mode and whether the frame triggered follow it.
- **Markers** The yellow marker left of the plot is the zero line, and the cyan one on the right is the trigger level. The cyan tick above the centre column marks where each triggered frame crossed the level.
- **Bottom line** Three measurements, each the mean over the frames of the last 250 ms. They start as Vpp, average and frequency. Average, RMS and duty cover whole cycles once a capture holds two, and RMS includes the DC level.
- **Axis labels** The voltage of each whole division from the zero line at the left edge, and the time from the trigger under every second vertical line. In roll the time counts back from the newest sample.

From 100 ms per division the trace scrolls in from the right instead of waiting for a trigger.

### Buttons on the trace screen

- **RUN** Stop or resume. STOP lets the capture in flight finish first.
- **AUTO** Autoset. It picks the most sensitive range that fits the signal and 0 V in six divisions, centres it, triggers mid-signal on a rising edge in Auto, and picks the fastest time base that shows two cycles. Coupling stays as set.
- **LEFT and RIGHT** Move the highlight through V/div, time base, coupling, trigger slope, trigger level, trigger mode, position, C1 and C2, wrapping at either end. Position and the cursors only show at the right end of the top line while highlighted.
- **UP and DOWN** Change the highlighted field. The trigger level moves a tenth of a division and position five pixels. V/div, time base and coupling hold while stopped.

UP and DOWN repeat while held for trigger level, position and cursors, and speed up after 1 s.

### Trigger modes

- **Auto** Draws an untriggered frame when it finds no edge.
- **Norm** Keeps the last triggered frame.
- **Sngl** Shows ARM while it waits, then freezes the first triggered frame and shows STOP. RUN arms it again. Sngl watches the input without gaps between frames, and in roll it keeps scrolling until the edge reaches the centre column.

### Cursors

Highlight C1 or C2. UP and DOWN move that cursor's voltage line a tenth of a division. OK puts the cursor in edit, shown by a white label, where LEFT and RIGHT move its time line. OK again leaves edit. With a cursor highlighted, the bottom line reads both levels, ΔV, ΔT and 1/ΔT.

### Settings page

LEFT and RIGHT step through the list, UP and DOWN change an option, RUN or OK starts an action, and MODE returns to the trace. From here you can:

- Run or clear zero calibration.
- Open the range bench and waveform memory.
- Set the probe to ×1 or ×10. At ×10 every voltage reads at the probe tip and the V/div label turns orange. The probe's own switch must be on ×10 as well.
- Turn axis labels on or off.
- Choose each bottom line measurement from peak to peak, average, frequency, maximum, minimum, RMS, period and duty cycle.
- Set up the trigger.

Zero calibration measures every range in DC and then AC with the probe tip on its ground clip. It refuses to save if the input is noisy or a zero is far from nominal.

The trigger rows:

- **Trigger type** Edge, or Pulse width, which fires on the trailing edge of a pulse shorter or longer than the width.
- **Pulse width** Shorter or longer than, and the width from 2 µs to 1 s in 1-2-5 steps. The scope can't tell apart pulses narrower than one sample at the current time base.
- **Trigger holdoff** Off, or 2 µs to 1 s. After a trigger the scope ignores further edges for this time. Set it longer than a burst and shorter than the gap between bursts to trigger on each burst's first edge.
- **Noise reject** Widens the trigger hysteresis from 2 px to 10 px, so noise near the level doesn't trigger.

AUTO resets the trigger to a rising edge.

### Signal generator

The generator puts a square wave on the CAL terminal, 1 Hz to 1 MHz with duty from 1 % to 99 %.

- **LEFT and RIGHT** Choose frequency, duty or output.
- **UP and DOWN** Frequency steps through 1, 2 and 5 times each power of ten, duty steps 1 %, and output toggles.
- **OK** Puts frequency or duty in edit, with a cyan mark under one digit. LEFT and RIGHT pick the digit and UP and DOWN change it. OK again leaves edit.
- **RUN** Switches the output on or off from any field.

The screen shows the frequency the timer actually makes. The output keeps running on the trace screen, and the scope saves the setting with the others.

### Waveform memory

Waveform memory keeps eight trace frames in flash, through power-off and firmware updates. Open it from the settings page. It lists each slot's V/div, time base and coupling, with a preview of the chosen one.

- **LEFT and RIGHT** Choose a slot.
- **RUN** Save the last frame from the trace screen into it.
- **OK** Show the slot on the trace screen, stopped, at its saved settings. Cursors, position and measurements work on it as on any stopped frame, and RUN resumes the live trace.
- **DOWN** Clear the slot.

Replacing or clearing a full slot takes a second press. MODE returns to the settings page.

### Range bench

The range bench measures each range's real scale from the CAL terminal. Open it from the settings page, put a ×1 probe on CAL and press RUN. A sweep takes about 6 s and ignores the buttons until it finishes. MODE returns to the settings page.

### About screen

The About screen shows the logo, name and version, then the system clock, uptime, VDDA, battery voltage, raw ADC readings and the stored zero table.

A crash shows a red screen with the faulting PC and fault registers, until you press POWER.

## Web app

### Starting it

The web app runs in your browser and does not require installation. Alternatively, use the GH pages version.

```bash
python3 web/serve.py
```

Open <http://localhost:8017>, press Connect and pick the fosscope port. After that the page connects by itself whenever it loads or the scope comes back on USB, until you press Disconnect. The port takes one program at a time, so you cannot do a separate connection over CLI while it's running. Close the page before running `scope.py` or others.

Adding `?demo` to the address plays a made-up 1 kHz square with no scope attached.

### Live tab

The Live tab gives you a full mirror of on-device state and controls. On screens other than the trace it shows a screenshot about once a second. Its buttons and the keyboard press the scope's own buttons. Arrows move, Enter is OK, and M, A and Space are MODE, AUTO and RUN.

### Lab tab

The page opens on the Lab tab, which adds a ton of features that can't fit on the hardware.

- **Scope controls** Run or Stop, Single and Auto beside the trace, and a Scope card with every trace and trigger setting. A Generator card sets the CAL frequency, typed or in 1-2-5 steps, its duty and its output.
- **Trace view** Zoom and pan, two time and two voltage cursors that read the trace, averaging over 4 to 64 frames, and persistence.
- **History** Keeps every frame of the last 1 to 30 minutes. Click or drag the trend or the bar under the trace to show any of them, with cursors, measurements and spectrum working on it. The cursors work on any kept frame while the scope keeps running.
- **Flags** Marks frames with CLIP, frames that fail the mask, and frames where a chosen measurement passes a threshold, and steps through them. Stop on a flagged frame halts the scope on the first frame that breaks a rule, such as Vpp above 1.2 V.
- **Reference and mask** Sets the current trace as a faint reference, saved to a file and opened again. The mask test flags every frame that leaves a voltage and time band around it, counts failures, and can stop the scope on the first one. It compares in volts and time, so the reference still applies after a V/div or time base change.
- **Measurements** All eight at once, each with its minimum, maximum and mean since the last reset. Between cursors limits them and the spectrum to the span from t1 to t2. Readings can differ slightly from the scope's, because the page measures the 300 samples of each frame and the scope measures the whole capture.
- **Spectrum** A Hann-windowed FFT in dBV with the interpolated peak, averaging over 4 to 64 frames, persistence and max hold.
- **Trend** Any measurement over the kept history, with the mean, standard deviation and range of the frames in view. The wheel zooms it, and Fit shows every kept frame.
- **Histogram** How any measurement spreads over the frames in the trend's span, with the mean, median and 90 % range. Clicking a bar steps through its frames.
- **Frequency response** Steps the generator from one frequency to another, up to 400 kHz, and reads the fundamental at each. Sweep with the probe on CAL and set that as the reference, then sweep a circuit's output to read its gain in dB and its −3 dB point. 31 steps from 100 Hz to 100 kHz take about 6 s.
- **Deep capture** 2048 samples at a chosen rate up to 857 kS/s, about seven screens, with the same cursors and spectrum.
- **Waveform memory** Reads the eight saved frames over USB for viewing and export.
- **Export and sessions** Export writes every kept frame as a CSV row of volts. Save session writes the kept frames, deep capture and waveform memory to a JSON file, and Load session reads one back with no scope connected.

History holds about 2 KB a frame, so 7 MB a minute at 60 frames a second. Each card folds from its title and moves by the grip beside it, and Reset order at the foot of the right column restores the default layout.

## USB shell

With the scope on and USB connected, fosscope appears as a serial port. `tools/scope.py` finds it and runs one command, or reads commands from stdin when given none.

```bash
python3 tools/scope.py stat
python3 tools/scope.py shot
python3 tools/scope.py gen 1000 50
python3 tools/scope.py cap 100000 1000
python3 tools/scope.py
```

`shot` saves the screen as a PNG, named by the time unless a file name follows. `help` lists every command. [usb-serial.md](usb-serial.md) has the full command reference.
