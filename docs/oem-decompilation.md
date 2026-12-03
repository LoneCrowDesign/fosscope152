# DSO-152 OEM Decompilation

How the stock application works, traced from a decompile of the image and from table dumps of it. [hardware-map.md](hardware-map.md) summarises it. Addresses are flash addresses in the OEM image. Confidence is Confirmed (traced in code), Inferred (from call pattern or constants) or Uncertain.

## 0. RAM map additions

The `.data` initial values come from the scatter-load table at 0x0800D598. The image stores 0x184 bytes compressed at 0x0800D5B8 (ARM RW LZ, decompressor at 0x08003D2C) for 0x20000000, and zero-fills 0x4DE4 bytes from 0x20000184. 

| Address | Meaning | Init | Evidence |
|---|---|---|---|
| 0x20000000 | Firmware version byte, loaded from record offset 0x3E (21), printed `v%d.%d` as "v2.1" | 0 | 0x08004E48, 0x08007BC0 |
| 0x20000018 | Framebuffer palette, 4 × RGB565 | 0x0000 black, 0x7BCF grey, 0xFFE0 yellow, 0xFFFF white | 0x0800A09C |
| 0x20000024 | Trigger mode names | "AUTO", "Normal", "Single" | 0x080070A0 |
| 0x20000030 | V/div labels for ×1, 14 slots | 10mV 20mV 50mV 100mV 200mV 500mV 1V 2V 5V 10V 20V 50V 100V | 0x080070A0 |
| 0x20000068 | V/div labels for ×10 | 100mV … 100V 200V 500V 1KV | 0x080070A0 |
| 0x200000A0 | Time/div labels, 24 | 10uS … 500S | 0x080070A0 |
| 0x20000112 | RUN (1) or STOP (0) | 1 | key RUN at 0x080068E0 |
| 0x20000113 | Probe ×10 flag, display and math only | 0 | 0x080070A0, 0x080073EC |
| 0x20000118 | Trigger level, −100..+99 px | 0 | 0x08005334, 0x0800731C |
| 0x2000011C | Vertical position, −100..+99 px | 0 | 0x0800528C, 0x0800731C |
| 0x20000120 | V/div index | 6 (1 V) | |
| 0x20000121 | Timebase index | 0 (10 µs) | |
| 0x20000123 | Trigger mode, 0 Auto, 1 Normal, 2 Single | 0 | MODE short at 0x08006690 |
| 0x20000124 | Edge, 1 rising, 0 falling | 0 (falling) | 0x08005334 and edge icon bitmaps |
| 0x20000125 | Calibration capture enable, store zero every frame | 0 | 0x08006C5C tail |
| 0x20000126 | Parameter selector | 0 | |
| 0x20000127 | Armed and waiting, hide waveform until first trigger | 0 | 0x0800528C |
| 0x20000129 | Autoset running | 0 | 0x08004A10 |
| 0x2000012A | Calibration page state, 0 off, 1 prompt, 2 running | 0 | 0x08004E48 |
| 0x2000012C | DMA write index snapshot = oldest sample, `1024 − CNDTR` | | 0x08005334 |
| 0x20000138..0x14C | Vave, Vmax, Vmin, Vpp, Fre (Hz), Vrms | | 0x08006C5C |
| 0x20000150 | Duty in 0.001 % | | 0x08006C5C |
| 0x20000154 | Period in µs | | 0x08006C5C |
| 0x20000158 | Mid level, raw ADC `(max+min)/2` | | 0x08006C5C |
| 0x2000015C | Triggered flag for Normal and Single | | 0x08005334 |
| 0x2000015D..0x161 | Autoset step, good count, bad count, vdiv-0 count, saved coupling | | 0x08004A10 |
| 0x20000162..0x164 | Calibration step, pass, saved V/div | | 0x08004E48 |
| 0x20000166, 0x20000168 | Frequency average count (u16) and running sum (double) | | 0x08006C5C |
| 0x2000018E | Framebuffer 300 × 200 × 2 bpp, 15000 bytes, row stride 75 | | 0x0800A2FC, 0x0800A09C |
| 0x20003C28 | Zero-offset table, in .bss so all zero until loaded | 0 | |
| 0x20003C54 | Waveform, `int32[300]` in pixels relative to zero | | 0x08006C5C |

Bytes 0x20000010..0x17 (1,2,3,4,6,7,8,9) and the word at 0x20000104 (1) have initial values but no code references them.

## 1. Main loop

`main` (0x0800BAB0) waits for POWER long (event 60), initialises the LCD, sets PC10, shows the splash, loads settings, then calls `app_loop_iteration` (0x08006A64) forever. There is no RTOS and no interrupt-driven acquisition. TIM3 only scans buttons and counts down the settings save.

One iteration, Auto mode (g_trig_mode = 0), not on the calibration page:

1. `key_handler` (0x080065C4).
2. If RUN, `acq_process` (0x08005334). Pauses DMA when timebase < 6, snapshots the ring position, runs the trigger search, builds the 300-pixel waveform and all measurements (0x08006C5C), steps autoset (0x08004A10), re-enables DMA.
3. Status bar (0x080070A0). RUN/STOP every pass, everything else only when `g_redraw`.
4. Clear framebuffer (memclr 15000 at 0x0800422A).
5. Graticule (0x08006B40).
6. Waveform (0x0800528C), skipped while 0x20000127 is non-zero.
7. Measurements (0x080073EC), only with detail view on.
8. Calibration overlay (0x08004E48).
9. "AUTO" label while autoset runs (0x080050CC).
10. Push framebuffer to LCD (0x0800A09C).
11. `key_handler` again.

Normal mode runs the same sequence without step 9. Single mode renders steps 4 to 10 only while 0x2000015C is non-zero.

### DMA and acquisition cycle

DMA1 channel 1 runs circular for ever (CIRC, MINC, 16-bit, high priority, set up in 0x08004868). Nothing restarts it per frame. `acq_process` reads the ring starting at the oldest sample, as below.

```c
if (g_tb_idx < 6) DMA_Cmd(ch1, DISABLE);
ram_2000012c = 0x400 - DMA1_Channel1->CNDTR;   // oldest sample
... sample(i) = g_adc_buf[(ram_2000012c + i) % 1024] ...
DMA_Cmd(ch1, ENABLE);                            // end of function, unconditional
```

From 1 ms/div up (index ≥ 6) DMA keeps writing during processing, so DMA may overwrite the newest samples while the code reads them. `acq_set_timebase` (0x080048B4) is the only full restart. It re-inits the channel (CNDTR back to 1024), fills the whole buffer with the current zero-offset value, sets ADC sample time, programs TIM1 and enables DMA.

Uncertain. Whether disabling and re-enabling the channel without rewriting CNDTR restarts the memory pointer at the buffer base on CH32F103, the code cannot tell. If it does, the `1024 − CNDTR` ring origin is wrong after every fast-timebase frame. A reimplementation should use one-shot DMA per frame or read the write position some other way.

### RUN and STOP

RUN short toggles 0x20000112. With STOP, `acq_process` is skipped, DMA keeps running unread, and the frame is redrawn every pass from the stored pixel array. Vertical position still moves the frozen trace because it is added at draw time. Changing V/div while stopped rescales the measurement text (it divides by the new range's constant) but not the trace.

When RUN is turned on in Normal or Single, and when MODE switches into Normal or Single while running, 0x20000127 is set. The waveform stays hidden until the first trigger clears it.

### Single

On the first trigger `acq_process` sets STOP, clears 0x20000127, builds the frame, disables DMA, refills the buffer with the zero level, then re-enables DMA anyway at the function exit. The captured frame keeps being redrawn because 0x2000015C stays 1. Pressing RUN re-arms. The redraw path in 0x080070A0 then draws an empty graticule (waveform hidden) and the screen holds until a trigger.

### Roll

There is no explicit roll mode. In Auto from 200 ms/div (index ≥ 13) the trigger search is skipped and the window is fixed at samples 724..1023 of the ring, the newest 300. With DMA free-running at those rates the trace scrolls right to left with the newest sample at the right edge. After a timebase change the buffer holds the zero level, so the trace starts flat and new data scrolls in. The same free-running window is shown in Auto at faster timebases whenever no trigger is found. Normal and Single cap the timebase at index 9 (10 ms/div).

## 2. Trigger

Search in `acq_process` (0x08005334). Every comparison works on `s(i) = (g_adc_buf[ring i] − zero[coupling][range]) / 4`, C signed division truncating toward zero. The level `L` is the RAM word 0x20000118.

### Which offset is which

0x20000118 is the trigger level and 0x2000011C is the vertical position.

- `acq_process` compares samples to 0x20000118 only.
- `draw_waveform` (0x0800528C) plots `y = 99 − clamp(wave[i] + *(0x2000011C), −100, 99)`.
- `draw_markers` (0x0800731C) draws the left (zero) marker at LCD y `116 − vpos` and the right (trigger) marker at `116 − clamp(trig + vpos)`.

Selector slot 1 is vertical position, slot 6 is trigger level, both range −100..+99 (DOWN clamps at −100, UP at 99, at 0x0800682E and 0x08006746). Settings record offsets 0x32/0x34 hold the trigger level and 0x36/0x38 hold the vertical position.

### Units

Both offsets are display pixels. One pixel is 4 ADC counts, so the level sits at `zero + 4·L` counts, about ±400 counts across the full ±100 range. Range 7 is the exception. Its trace is drawn at 3.2 counts per pixel (see section 3) but the trigger still uses `/4`, so on the 2 V range the trigger fires 25 % away from where the marker is drawn.

### Edge detection

A three-state scan looks for crossings between sample `i` and sample `i+2`, strict on both sides, with no hysteresis.

```c
// rising (edge==1), state 0
if (L < s(i+2) && s(i) < L) { t1 = i+1; i = i+1; state = 1; }
// state 1 looks for the opposite crossing -> t2
// state 2 looks for the same crossing again -> t3
```

Edge 1 is rising, edge 0 falling, confirmed by the icon bitmaps at 0x08009929+0x1C and +0x2A. Default is falling.

`t1` is the trigger point. `t2` is computed but never used. `t3` closes one full period and feeds frequency, period, duty and RMS.

The strict two-sample test acts as a slope filter. The signal must move from at most `L−1` to at least `L+1` pixels within two samples, roughly 8 counts. A sine of amplitude A pixels and period P samples only triggers if A ≳ P/2π. Slow edges relative to the sample rate never trigger. This may explain part of the manual's "below 45 Hz" autoset limit, but that link is Inferred.

### Search windows

| Mode | Edge | Search range for t1 | Displayed window |
|---|---|---|---|
| Auto, timebase < 13 | rising | 300..1023 | t1..t1+299 |
| Auto, timebase < 13 | falling | 300..723 | t1..t1+299 |
| Auto, timebase ≥ 13 | either | no search, t1 = 724 | newest 300 |
| Normal | either | 300..1023 | t1..t1+299 |
| Single | either | 0..1023 | t1..t1+299 |

Only Auto falling bounds the search at 723 so that the 300-sample window stays inside the record. Every other case can find t1 up to 1023, and the window then wraps modulo 1024 into the oldest samples, giving a discontinuity at x = 1024 − t1. Do not copy.

### Pre-trigger and horizontal position

The trigger sits at the left edge, x = 0. There is no pre-trigger display and no horizontal position control. The first 300 samples of the record are searched over but never shown in Auto and Normal.

### Auto timeout

There is no timeout. Each frame is judged alone. If no trigger is found in the current record, t1 defaults to 724 and the newest 300 samples are shown immediately.

### Normal

If no trigger is found, 0x2000015C = 0 and the pixel array and measurements are left untouched. The frame is still redrawn every pass, so the last triggered trace stays on screen.

## 3. Display

### Screen layout (320 × 240 landscape)

| Region | LCD pixels | Content | Evidence |
|---|---|---|---|
| Trigger mode text | x 10..70, y 0..19 | "AUTO"/"Normal"/"Single" | 0x080070A0 |
| Edge icon | x 78..84, y 3..16 | 7 × 14 bitmap | 0x0800731C |
| Zero marker strip | x 0..9, y 17..223 | 10 × 7 arrow at y `116 − vpos` | 0x0800731C |
| Waveform area | x 10..309, y 20..219 | 300 × 200 framebuffer | 0x0800A09C |
| Trigger marker strip | x 310..319, y 16..220 | 10 × 7 arrow at y `116 − (trig + vpos)` | 0x0800731C |
| V/div | x 10..60, y 222..239 | label | 0x080070A0 |
| Probe | x 72..122 | "X1" or "X10" | |
| Time/div | x 135..185 | label | |
| Coupling | x 198..248 | "DC", "AC" ("GND" for value 2, unreachable) | |
| RUN/STOP | x 260..310 | "RUN" black on 0x07E0, "STOP" white on 0xF800 | |

Status boxes use the colour array copied from 0x0800D374 (`0x0000` then eight `0xFFE0`). The selected slot's entry becomes `0x001F`. Index 0 has no box, so slot 0 highlights nothing. The mapping is slot 1 zero marker, 2 V/div, 3 probe, 4 time/div, 5 coupling, 6 trigger marker. Entries 7 and 8 (edge icon, mode text) can never be selected.

### Graticule (0x08006B40, framebuffer coordinates)

- Border rectangle (0,0)–(299,199), palette 1 (grey).
- 11 vertical dotted lines (4 on, 1 off) at x = 24 + 25k, k = 0..10. The one at x = 149 is solid.
- 8 horizontal dotted lines at y = 24 + 25k, k = 0..7. The one at y = 99 is solid.
- Ticks every 5 px on the centre axes, x 0..295 at y 98..101 and y 0..195 at x 148..151.

That gives 12 × 8 divisions of 25 px. Zero volts with vpos 0 is framebuffer y 99, LCD y 119.

### Framebuffer

300 × 200 at 2 bpp in RAM (0x2000018E), cleared and fully redrawn each frame, then streamed to LCD window (10,20)–(309,219) through the palette at 0x20000018. Indices are 0 black, 1 grey graticule, 2 yellow trace, 3 white text.

### ADC counts to pixels (0x08006C5C)

```c
if (g_vdiv_idx == 7) wave[i] = ((adc - zero) * 5) / 16;  // 3.2 counts/px
else                 wave[i] =  (adc - zero) / 4;        // 4 counts/px
```

So 25 px/div equals 100 counts per division on every range except range 7 (80 counts). There is no per-range display table. The V/div a division really represents comes from the analog gain, and only range 7 gets a software correction. The screen spans ±400 counts of the 4096-count ADC, so the signal can be far off screen and still be measured.

The pixel array is never clamped. Only `draw_waveform` clamps, after adding the vertical position, so a trace past the edge draws as a flat line along it. Measured on hardware, the analog path reaches from 2082 counts below zero to 1740 above, which is −520 to +435 px. The manual vertical position of ±100 px brings about ±200 px, ±8 divisions, into view, and AUTO's step 4 uses the same position to fit a DC signal. Max, min, mean, Vpp and RMS all work from raw ADC values, so they stay correct off screen up to the analog limits. Nothing in the firmware detects those limits, and a clipped signal reads as a valid but wrong measurement.

### Per-range measurement scale (0x0800D2E8)

```
int32[11] = 1600, 800, 400, 200, 100, 40, 20, 8, 4, 2, 1
```

Measurements compute `V × 100 = ((adc − zero) × 20) / table[range]`. With 100 counts per division this gives `mV/div = 20000 / table`.

| Index | Label | 20000/table (mV/div) |
|---|---|---|
| 0 | 10 mV | 12.5 |
| 1 | 20 mV | 25 |
| 2 | 50 mV | 50 |
| 3 | 100 mV | 100 |
| 4 | 200 mV | 200 |
| 5 | 500 mV | 500 |
| 6 | 1 V | 1000 |
| 7 | 2 V | 2500 (display rescaled to 2000 by the 5/16 path) |
| 8 | 5 V | 5000 |
| 9 | 10 V | 10000 |
| 10 | 20 V | 20000 |

The EEVblog claim checks out except for the "×10". `20000/table` is mV per 100 counts, which is mV per displayed division. Ranges 0 and 1 are drawn at 12.5 and 25 mV/div while labelled 10 and 20, with no display correction. Their measurements are right if the table matches the hardware.

### Horizontal mapping

One sample per pixel. The 300 samples starting at t1 fill x = 0..299, joined by Bresenham lines (0x0800A560). There is no decimation, interpolation, peak detect or zoom. The other 724 samples of the record are only used by the trigger search.

## 4. Measurements (0x08006C5C, text in 0x080073EC)

`z = zero[coupling][range]`, `a(i)` = raw ADC at ring index i.

| Value | RAM | Window | Formula |
|---|---|---|---|
| Vmax | 0x2000013C | 300 shown samples | `(max a − z) × 20` |
| Vmin | 0x20000140 | 300 shown samples | `(min a − z) × 20` |
| Vave | 0x20000138 | 300 shown samples | `(Σ(a − z) / 300) × 20` |
| Vpp | 0x20000144 | 300 shown samples | `|Vmax − Vmin|` |
| Vrms | 0x2000014C | [t1, t3), one period | `sqrt(Σ((a − z) × 20)² / n)` |
| Mid | 0x20000158 | 300 shown samples | `(max a + min a) / 2`, raw counts |
| Dut | 0x20000150 | [t1, t3) | `count(a ≥ mid) × 100000 / (t3 − t1)` |
| Fre | 0x20000148 | [t1, t3) | average of `rate / (t3 − t1)`, see below |
| Cyc | 0x20000154 | [t1, t3) | `1000000 × (t3 − t1) / rate`, µs |

Frequency and period come from consecutive same-direction crossings of the trigger level, with one-sample resolution. Duty uses a different threshold, the mid level. Before Cyc, t3 is forced to at least t1 + 1.

The frequency average works as follows.

```c
if (cnt <= 20) { sum += (double)(g_sample_rate_hz / (unsigned)(t3 - t1)); cnt++; }
else           { freq = (int)(sum / cnt); cnt = 0; sum = 0; }
```

So 21 values are averaged and the display updates every 22nd processed frame, discarding that frame. When t3 < t1 (no full period) the unsigned division yields 0, which is averaged in and drags the reading down.

The RMS loop uses soft-float helpers. Identities are Inferred from arguments (0x0800C9DA int→double, 0x0800BB30 `pow(x, 2.0)` with the 2.0 constant, 0x0800CA30 and 0x0800D154 int64↔double for the accumulator, 0x08003E14 64-bit divide, 0x0800C508 `sqrt`, 0x0800C97C double→int). It is true RMS including DC, over one period.

### Display and units

Voltages print as `(k × (X / table)) / 100` and `|k × (X / table)| % 100` with `%d.%02dV`, where k is 1, or 10 with the probe flag. Fre prints integer Hz as `%d.%03dkHz`. Dut prints `%02d.%d%%` from 0.001 % units. Cyc prints µs as `%d.%03dms`.

### Compact and detailed view

There is no compact measurement view. With `g_detail_view = 0` no measurement text is drawn. With 1 all eight are drawn into the framebuffer in palette 3 at 16 px, left column x 10 (Vmax, Vmin, Vave, Vrms) and right column x 170 (Vpp, Fre, Dut, Cyc), rows y 10, 26, 42, 58. Measurements are recomputed only when `acq_process` runs (Auto every frame, Normal and Single on trigger).

## 5. Autoset (AUTO short, state machine at 0x08004A10)

The key handler sets 0x20000129 and calls step 0 directly. Later steps run once per frame from `acq_process`, so autoset only advances in Auto with RUN, which step 0 forces. `a = t1`, `d = t3 − t1`.

0. Disable buttons, V/div = 9 (10 V), timebase = 0, vpos = 0, trigger level = 0, mode Auto, save coupling then force AC (PA3 low), RUN, apply.
1. Find a period of 10 to 150 samples. Each frame counts good (10 < d < 150) or bad. After 3 bad, timebase+1. After 3 good, or after 5 frames at V/div 0, go to step 2. Past timebase 9 with V/div > 0, timebase resets to 0 and V/div steps down one. Delay `10·tb + 1` ms per frame.
2. Gain. If any shown pixel exceeds +30 (1.2 div above zero), go on. Otherwise V/div−1 and wait, until V/div 0.
3. Refine timebase. Wants d > 40. After 3 bad, timebase−1. After 3 good or at timebase 0, go on.
4. Coupling and offsets. If the original coupling was AC, leave AC with vpos 0 and trigger 0. If DC, restore DC, then fit the trace. One scan over the 300 pixels steps vpos down by 1 while a pixel sits at +98 or above, and a second scan steps it up while one sits at −98 or below (0x08004C9E to 0x08004D4A). When vpos would pass ±98, it resets to 0, V/div goes up one (max 9), and the scan stops until the next frame. Then set trigger level to `(max + min) / 2` of the pixel array.
5. Re-enable buttons, clear 0x20000129, save settings.

Settle delays in steps 2 to 4 come from 0x0800D3B8, read as `u16` at stride 4. They hold the record fill time for timebases 0..8 (2, 2, 4, 8, 16, 40, 50, 100, 205 ms). Past index 8 the read runs into the next constants and returns 4, 0, 0 ms, so at 10 ms/div and slower autoset judges a buffer mostly from before the last change.

Effective lower limit from the windows alone is about 2500 S/s ÷ 150 ≈ 17 Hz. The manual's 45 Hz figure is not explained by the code with certainty. Stale buffers at timebase 9 and the slope filter in section 2 are the likely causes (Inferred).

POWER cannot turn the unit off during autoset because the button scanner is disabled.

## 6. Calibration page

Entry is OK long (90) in `key_handler`, accepted only in Auto mode, which sets 0x2000012A = 1. While 0x2000012A or 0x20000129 is non-zero, only RUN (4) and OK (9) are handled. OK toggles the page off.

Prompt (state 1). The main loop calls only 0x08004E48, which on redraw sets RUN, runs one `acq_process`, draws a box at (85,69)–(235,169) in 0x41BA with the "Calib" and "Please press 'RUN'…" text and `v2.1`, and remembers V/div in 0x20000164.

Running (state 2, entered by RUN, which also sets 0x20000125). The normal Auto pipeline runs every frame, and `measure` (0x08006C5C) ends with the store below.

```c
if (ram_20000125 && g_trig_mode == 0)
    g_cal_zero_table[g_coupling_ac][g_vdiv_idx] = (max + min) / 2;  // raw counts, 300 shown samples
```

Then 0x08004E48 steps the sequence. It disables buttons, sets V/div = (saved + k) mod 11, k++, delays 100 ms. After 12 steps (k reaches 12) it toggles `g_coupling_ac` and repeats. After the second pass it clears 0x20000125 and 0x2000012A, restores coupling and V/div, re-enables buttons, saves to flash, and calls 0x0800794C if the legacy magic at 0x0800FC50 is not 0x41.

Each range's zero is taken from one frame, captured after that range was selected and the 100 ms delay ran. There is no gain calibration and no averaging.

Weaknesses:

- The coupling toggle only changes RAM. PA3 is never driven, so the second table is measured with the first coupling's hardware state.
- The zero is `(max + min) / 2` from one frame, so it is noise-sensitive.
- 100 ms is shorter than the record time from 10 ms/div up, so slow timebases mix samples from the previous range.
- `0x0800794C` erases the page and writes a legacy-format record at 0x0800FC00. Assuming 1 KB pages, this wipes the record just written at 0x0800FE00. Next boot loads the legacy record (calibration kept, vpos and trigger level reset to 0) and rewrites 0x0800FE00. Every later save erases the legacy copy again.
- The zero table is .bss. An unconfigured unit has all zeros, which puts the trace about 512 px off screen until calibrated.

`settings_defaults` (0x08007A50) is byte-for-byte the same routine as `settings_save_to_flash`. It writes whatever RAM holds, so "defaults" means the .data values listed in section 0.

## 7. Confirmations and corrections

- **Probe ×10 (0x20000113)** Confirmed as the probe factor, but it is software only. It selects the ×10 label table and multiplies measurement results by 10. No GPIO changes. Toggled by UP or DOWN in slot 3.
- **RUN flag (0x20000112)** RUN = 1, STOP = 0. Drawn as RUN/STOP every frame. Forced to 1 by autoset and the calibration page, cleared by a Single trigger.
- **Trigger mode (0x20000123)** 0 Auto, 1 Normal, 2 Single, cycled by MODE short. Switching away from Auto clamps the timebase index to 9 without calling `acq_set_timebase` (0x080066EC), so TIM1 keeps the old slower rate while the label says 10 ms until the timebase changes again.
- **Calibration flag (0x20000125)** Calibration capture enable. Set by RUN on the calibration page (and by RUN while autoset runs, unreachable since buttons are off). Cleared by MODE into Normal or Single and by the end of calibration.
- **Armed flag (0x20000127)** Hides the waveform after arming Normal or Single until the first trigger.
- **AUTO long (50)** No handler. The event is not cleared and lingers until the next key event. OK short (9) outside the calibration page behaves the same.
- **Param slot 0** Neutral position. UP and DOWN do nothing, nothing is highlighted, RUN long toggles detail view (as in slots 2 to 5). Slot 1 RUN long zeroes vpos, slot 6 RUN long zeroes trigger level. The selector is not saved and boots at 0.
- **V/div reach** UP stops at index 9 (10 V) and autoset also caps at 9. Index 10 (20 V, mux tap ×1/40) is unreachable from the UI, matching the manual's 10 mV to 10 V.
- **ADC sample time** Timebase index 7 uses 71.5 cycles like index 6 (case 7 at 0x0800497C). 239.5 cycles starts at index 8.
- **Timebase table errors** TIM1 periods give 25 samples/div except at four timebases.

| Index | Label | Actual rate | Actual s/div | Integer `g_sample_rate_hz` |
|---|---|---|---|---|
| 14 | 500 ms | 62.5 S/s | 400 ms | 62 |
| 15 | 1 s | 31.25 S/s | 800 ms | 31 |
| 20 | 50 s | 0.625 S/s | 40 s | 0 |
| 21 | 100 s | 0.3125 S/s | 80 s | 0 |

`g_sample_rate_hz` is an integer, so it reads 2 instead of 2.5 at 10 s/div, and 0 from 50 s/div up. Fre and Cyc are wrong at those timebases (Cortex-M3 returns 0 on divide by zero).

- **Backlight PC9** Active low, confirmed. The splash is drawn with the backlight off, then `GPIO_ResetBits(GPIOC, PC9)` turns it on (0x0800B954).
- **Record magic 21** Also the firmware version shown on the calibration page as "v2.1".
- **Defaults** 1 V/div, 10 µs/div, DC, falling edge, Auto, RUN, ×1, detail off, offsets 0, generator 1 kHz 50 %.

## 8. Other findings

- **Battery monitoring** Absent, confirmed. ADC1 is only ever configured for channel 1 and PA7 is never set up.
- **Auto power-off** Absent, confirmed. TIM3 only scans buttons and runs the save countdown. POWER is also dead while the scanner is disabled (autoset, calibration run).
- **Splash timing** Power latches only after the POWER long press (≈0.94 s). Then LCD init, PC10 high, logo bitmap (0x08008BB7, 4 bpp), "DSO152", the GBK string 深圳菲尼瑞斯科技有限公司 and `Cn:http://www.fnirsi.cn`. 150 ms later the backlight turns on, followed by 1100 ms of hold. The splash shows no version.
- **Hidden or dead features** GND coupling string and value 2 exist but cannot be selected. V/div index 10 and the 50 V/100 V/200 V/500 V/1 kV labels are unused. Generator frequency and duty have no UI. Edge-icon and mode-text highlight colours exist but no slot reaches them.

Bugs not to copy:

1. Trigger window wraps past the end of the record in Auto rising, Normal and Single (section 2).
2. Range 7 trigger uses 4 counts/px while its trace uses 3.2.
3. Ranges 0 and 1 are drawn at 12.5 and 25 mV/div under 10 and 20 mV labels.
4. Four timebases off by 20 %, and integer sample rate breaks Fre and Cyc at slow timebases.
5. Frequency average includes zeros from frames without a full period.
6. Measurement resolution. `X / table` truncates to 10 mV before the probe ×10, so steps are 10 mV on ×1 and 100 mV on ×10. On the 10 mV range one step is 0.8 div.
7. Values between −1 V and 0 V print without the minus sign, since the integer part is 0.
8. Autoset settle table has only 9 entries but is indexed up to 11.
9. MODE out of Auto clamps the timebase index without reprogramming TIM1.
10. Calibration does not drive PA3 for the second coupling and wipes its own settings record via the legacy writer.
11. Every UI change erases the settings page about 525 ms later. Calibration erases it twice.
12. The trigger has no hysteresis. The two-sample strict test rejects slow edges and accepts any noise step of 2 px.
13. With STOP, changing V/div rescales the measurement text but not the frozen trace.

I checked the Bresenham routine (0x0800A560) for an off-by-one because it loops `max + 2` times. The first pixel is plotted twice and the line ends exactly on its endpoint, so it does not write past the framebuffer.

## Uncertain

- CH32F103 DMA behaviour when a circular channel is disabled and re-enabled without rewriting CNDTR, which decides whether the ring origin is right at fast timebases.
- Soft-float helper identities in the RMS and frequency code (by call pattern, high confidence).
- Flash page size is assumed 1 KB, which is what makes the save and legacy writer erase each other's record.
- Cause of the manual's 45 Hz autoset limit.
