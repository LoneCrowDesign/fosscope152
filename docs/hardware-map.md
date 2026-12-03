# DSO-152 hardware map

Disassembly of the OEM application image `DSO152_APP_V0.1.bin` (SHA-256 `4b79cb40…26b2631e`) supplies this map. Function addresses below refer to that image. The redrawn schematic ([DSO152_schematics_en.pdf](https://github.com/Atlan4/DSO152-custom-firmware/blob/main/DSO152_schematics_en.pdf)) and firmware from @Atlan4 fill in the rest.

## MCU and memory

| Item | Value | Source |
|---|---|---|
| MCU | CH32F103R8T6, LQFP64, STM32F103R8 compatible | schematic, CH32F103 datasheet |
| Flash | 64 KB at 0x08000000 | OEM image |
| RAM | 20 KB, OEM initial SP 0x20004F68 | OEM vector table |
| Stock USB bootloader | 0x08000000 to 0x08003BFF | OEM link address, USB shell |
| Application slot | 0x08003C00 upward, OEM image ends at 0x0800D66C | OEM image |
| fosscope waveform pages | 0x0800E400 to 0x0800F3FF, four 1 KiB pages, two saved frames each | `firmware/src/wave.c` |
| fosscope settings pages | 0x0800F400 to 0x0800FBFF, two 1 KiB pages | `firmware/src/settings.c` |
| OEM settings and calibration page | 0x0800FC00 to 0x0800FFFF, data written at 0x0800FE00 | `0x08007DA4` |

The OEM image is a raw binary with a plain Cortex-M3 vector table at offset 0. It has no header, checksum or encryption. `main` sets `VTOR = 0x08003C00` before enabling interrupts.

Read protection is on. FLASH_OBR reads 0x03FFFFFE (RDPRT set), the RDP option byte at 0x1FFFF800 reads 0x00 against the unprotected key 0xA5, and FLASH_WRPR reads 0xFFFFFFFF. Code running from flash can still read all of it, and the bootloader and settings page dumps came out this way. On STM32F1-compatible parts RDP also write-protects the first 4 KB, so replacing the bootloader in place needs an SWD probe on PA13 and PA14, and clearing RDP mass-erases the chip. A dump of the bootloader and of the settings page at 0x0800FC00, with the OEM image, is enough to restore stock over SWD.

## Clocks

| Item | OEM value |
|---|---|
| HSE | 8 MHz crystal |
| SYSCLK | 80 MHz (HSE × 10 PLL), above the 72 MHz rating |
| APB1 | 40 MHz (÷2), timer clock 80 MHz |
| APB2 | 80 MHz |
| ADC clock | 40 MHz (PCLK2 ÷ 2), far above the 14 MHz rating |
| Flash wait states | 2 |
| SysTick | HCLK ÷ 8, used only for busy-wait delays |

Atlan4's firmware runs at 72 MHz with a 12 MHz ADC clock, plus an optional 36 MHz turbo mode. Running in spec lowers the top sample rate. Acquisition has the details.

## Pin map

| Pin | Function | Direction and level | Source |
|---|---|---|---|
| PA0 | Calibration and generator output, TIM2_CH1 PWM | AF push-pull, plain GPIO at 0 % or 100 % duty | OEM `0x0800B4C4`, schematic |
| PA1 | Scope input, ADC1 channel 1 | analog | OEM `0x080044A4`, schematic |
| PA2 | 10× attenuator relay via Q1 | output, 1 = relay on | OEM `0x080050F4`, schematic |
| PA3 | AC/DC optocoupler | output, 1 = DC (opto shorts the 47 nF cap) | OEM `0x080067B4`, schematic |
| PA4, PA5, PA6 | 74AC4051 address A, B, C | output | OEM `0x080050F4`, schematic |
| PA7 | Battery voltage via 10 k / 10 k divider, ADC1 channel 7 | analog, unused by OEM | schematic, measured ÷2 on hardware |
| PA8 | LCD RESX | output | OEM `0x0800AD84` |
| PA9 | DOWN button | input pull-up, active low | OEM `0x0800BA5C`, Atlan4 `hw.h` |
| PA10 | RUN button | input pull-up, active low | OEM, Atlan4 |
| PA11, PA12 | USB D−, D+ | used only by the bootloader | schematic |
| PA13, PA14 | SWDIO, SWCLK | debug pads | breakout README |
| PA15 | LCD CSX | output, held low | OEM `0x0800AD84` |
| PB0 to PB15 | LCD DB0 to DB15 | output, whole port written via ODR | OEM, breakout |
| PC3 | LEFT (rocker) | input pull-up, active low | OEM, Atlan4 |
| PC4 | OK (rocker press) | input pull-up, active low | OEM, Atlan4 |
| PC5 | RIGHT (rocker) | input pull-up, active low | OEM, Atlan4 |
| PC6 | UP | input pull-up, active low | OEM, Atlan4 |
| PC7 | MODE | input pull-up, active low | OEM, Atlan4 |
| PC8 | AUTO | input pull-up, active low | OEM, Atlan4 |
| PC9 | LCD backlight | output, 0 = on | OEM `0x0800B954` clears it after drawing the splash, schematic |
| PC10 | Power self-hold (Q4) | output, 1 = stay on, 0 = power off | OEM `main`, `0x080065C4`, schematic |
| PC11 | POWER button | input pull-up, active low | OEM `0x0800A9F8`, schematic |
| PC13 | LCD D/CX (RS) | output | OEM, breakout |
| PC14 | LCD WRX | output | OEM, breakout |
| PC15 | LCD RDX | output, held high | OEM `0x0800AF24` |

PA15, PB3 and PB4 are JTAG pins at reset. Firmware must remap AFIO to SWD-only before using them.

## Power

Pressing POWER turns on the battery P-MOSFET through a diode, so the MCU runs only while the user holds the button. The OEM `main` initialises peripherals, then waits until the button scanner reports a POWER long press (≈0.94 s), and only then sets PC10. Releasing POWER earlier lets the unit die. A short POWER press while running clears PC10, which cuts power.

A replacement firmware must set PC10 within the time the user is willing to hold the button. Setting it on the first instruction of `main` gives instant-on behaviour, at the cost of turning on from accidental brief presses.

## Display

ST7789, 320×240 landscape, 8080 16-bit parallel on GPIOB with control lines on PC13, PC14, PC15, PA15 and PA8. The OEM init (`0x0800AF24`) pulses PA8 reset, then sends SLPOUT, MADCTL 0x00, COLMOD 0x05, porch and voltage settings (B2, B7, BB, C0, C2 to C6, D0), gamma tables E0 and E1, INVON, DISPON. The panel needs inversion, so firmware writes colours as inverted RGB565.

The OEM write-command helper is `0x08008598` and the write-data helper is `0x08007FE0`.

## Buttons

The TIM3 interrupt (`0x0800B60C`) polls all nine buttons every 2.1 ms (80 MHz ÷ 8000 ÷ 21). Scanner `0x0800A9F8` produces one event code in RAM byte `0x20000101`.

| Button | Pin | Short code | Long code | Auto-repeat |
|---|---|---|---|---|
| MODE | PC7 | 1 | 10 | no |
| UP | PC6 | 2 | 20 | yes |
| DOWN | PA9 | 3 | 30 | yes |
| RUN | PA10 | 4 | 40 | no |
| AUTO | PC8 | 5 | 50 | no |
| POWER | PC11 | 6 | 60 | no |
| LEFT | PC3 | 7 | 70 | no |
| RIGHT | PC5 | 8 | 80 | no |
| OK | PC4 | 9 | 90 | no |

A press loads a 450-tick countdown. Release before it reaches 2 emits the short code. Reaching 2 emits the long code (≈0.94 s). Auto-repeat keys reload to 40 ticks after the long event, giving ≈80 ms repeats.

## Analog front end

Signal path, per the schematic and confirmed by the OEM range table:

1. BNC input, AC coupling capacitor bypassed by the PA3 optocoupler.
2. Compensated divider, with relay K1 (PA2) switching in the high-voltage attenuation.
3. TL084 unity buffer.
4. Resistor ladder with taps ×1, ×1/2, ×1/5, ×1/10, ×1/20, ×1/40 and ground. The 74AC4051 selects the tap, with PA6, PA5 and PA4 as channel bits 2, 1 and 0.
5. TL084 gain stage (≈6.7×) with a fixed DC offset from VDDA, so 0 V sits mid-scale.
6. PA1 ADC input.

Vertical position and trigger level are pure software, with no programmable offset. Mux channel 6 grounds the amplifier input, which gives a true zero reference for calibration without unplugging the probe. The OEM firmware never selects it.

OEM range table (`0x080050F4`), index stored in RAM byte `0x20000120`:

| Index | Label | Relay PA2 | Mux channel | Implied V/div with relay = ÷50 | Measured V/div |
|---|---|---|---|---|---|
| 0 | 10 mV | 0 | 0 (×1) | 10 mV | 11.5 mV, derived |
| 1 | 20 mV | 0 | 1 (×1/2) | 20 mV | 23.0 mV, derived |
| 2 | 50 mV | 0 | 2 (×1/5) | 50 mV | 57.0 mV, derived |
| 3 | 100 mV | 0 | 3 (×1/10) | 100 mV | 114 mV, derived |
| 4 | 200 mV | 0 | 4 (×1/20) | 200 mV | 226 mV |
| 5 | 500 mV | 1 | 0 | 500 mV | 500 mV |
| 6 | 1 V | 1 | 1 | 1 V | 0.998 V |
| 7 | 2 V | 1 | 2 (×1/5) | 2.5 V | 2.47 V |
| 8 | 5 V | 1 | 3 | 5 V | 4.94 V |
| 9 | 10 V | 1 | 4 | 10 V | 9.82 V |
| 10 | 20 V | 1 | 5 (×1/40) | 20 V | 19.6 V |

The OEM UI stops at index 9, so index 10 is unreachable and the usable span is 10 mV to 10 V as the manual says.

The OEM measurement scale table at `0x0800D2E8` (1600, 800, 400, 200, 100, 40, 20, 8, 4, 2, 1) implies 12.5 mV, 25 mV and 2.5 V per 100 ADC counts for indices 0, 1 and 7 instead of the labelled 10 mV, 20 mV and 2 V. The OEM draws every range at 4 counts per pixel except index 7, which it rescales to 3.2. Real gains must come from calibration against a known source.

The measured column comes from the range bench in `firmware/src/range.c`. It steps the CAL terminal from ground to VDDA (3.313 V) through a ×1 probe, averages 1024 samples per level, and takes V/div as volts per 100 ADC counts, the OEM's screen scale. Positive input raises the count. On indices 0 to 3 the 3.3 V step clips, so those rows divide the relay-on reading of the same tap by the relay attenuation.

| Tap | Nominal | Measured, relay on |
|---|---|---|
| 0 | 1 | 1 |
| 1 | 1/2 | 1/1.996 |
| 2 | 1/5 | 1/4.946 |
| 3 | 1/10 | 1/9.875 |
| 4 | 1/20 | 1/19.64 |
| 5 | 1/40 | 1/39.28 |

The relay attenuates ÷43.4, not ÷50. Taps 4 and 5 give 43.46 and 43.28, and that agreement also shows index 4's peak of 3547 counts sits below any compression. So the relay-off ranges read about 13 % less sensitive than labelled, and the relay-on ranges match their labels within 2 % except index 7, which is a 2.5 V range. The ladder drifts up to 2 % from nominal, so each range needs its own gain constant.

The amplifier output clips at about 3820 counts, 1740 above zero and four times the screen's ±400. An AC-coupled step past zero drives the reading down to 0, so on the negative side the ADC floor limits first, 2082 counts below zero. Grounding the amplifier through mux channel 6 reads 2082 in both relay states. The probe input at 0 V reads up to 11 counts lower on tap 0 and converges on 2081 as the tap attenuates, so the input buffer adds an offset that channel 6 does not see. Mux channel 7 reads 0 in both relay states, so it pulls the amplifier input below ground or leaves it floating low. Nothing uses it.

## Acquisition

ADC1 runs in single-channel, externally triggered mode on TIM1_CC1 (PWM mode 1, compare at half period). DMA1 channel 1 moves `ADC1->DR` into a 1024-sample `uint16_t` buffer at `0x20004104`. Setup is in `0x08004688` and the per-timebase reconfiguration in `0x080048B4`.

The OEM has 24 timebases, indexed by RAM byte `0x20000121`. TIM1 prescaler and period come from tables at `0x0800D344` and `0x0800D314`. Every timebase gives 25 samples per division.

| Index | s/div | Sample rate | ADC sample time |
|---|---|---|---|
| 0 | 10 µs | 2.5 MS/s | 1.5 cycles |
| 1 | 20 µs | 1.25 MS/s | 7.5 cycles |
| 2 | 50 µs | 500 kS/s | 13.5 cycles |
| 3 | 100 µs | 250 kS/s | 28.5 cycles |
| 4 | 200 µs | 125 kS/s | 41.5 cycles |
| 5 | 500 µs | 50 kS/s | 55.5 cycles |
| 6 | 1 ms | 25 kS/s | 71.5 cycles |
| 7 | 2 ms | 12.5 kS/s | 71.5 cycles |
| 8 to 23 | 5 ms to 500 s | 5 kS/s down to 0.05 S/s | 239.5 cycles |

Four entries in the TIM1 tables run 25 % fast. Index 14 (500 ms) is really 400 ms/div, 15 (1 s) is 800 ms, 20 (50 s) is 40 s and 21 (100 s) is 80 s.

DMA runs in circular mode forever and the OEM never restarts it per frame. It reads the ring from `1024 − CNDTR`, the oldest sample.

The 2.5 MS/s figure is real but depends on the 40 MHz ADC overclock (14 ADC cycles = 350 ns). In spec the ADC tops out at 1 MS/s. The CH32F103 datasheet lists one ADC, so the STM32 dual interleaved mode is not available. Atlan4's firmware tried it and got no data from ADC2.

Our `acq_capture` (`firmware/src/acq.c`) uses the same TIM1_CC1 trigger with DMA1 channel 1 in one-shot mode, at 72 MHz with the ADC at 12 MHz. Captures of the CAL generator at 10 kS/s to 857 kS/s count its period to the sample, and 32k samples of a constant input at 857 kS/s held within 12 counts. The sample time is the longest that fits the period, 1.5 cycles at 857 kS/s and 71.5 at 100 kS/s. An update event (EGR UG) does not clear the timer counter on this part, checked on TIM4 over the shell. A count left above a smaller new ARR runs on to 0xFFFF first, which delays a capture by up to 900 µs, so `acq_start` zeroes CNT.

With TSVREFE (ADC_CR2 bit 23) set, every channel on the CH32F103 reads the internal reference, about 1.2 V, instead of its pin. Enable it only while converting channel 16 or 17, and clear it before converting a pin. On hardware with TSVREFE off, a pin driven low reads 0, the battery reads 2532 at 4.10 V, VREFINT reads 1482 at VDDA 3.31 V, and the open scope input on 20 V/div DC reads 2082.

## Generator

TIM2_CH1 PWM on PA0. ARR = 99, so duty steps in 1 % increments. PSC = 80 MHz ÷ 100 ÷ frequency. Frequency lives in RAM word `0x20000174` (default 1 kHz), duty in RAM byte `0x20000178` (default 50).

Our `gen_set` splits the whole 72 MHz period across PSC and ARR instead, so frequency is exact wherever 72 MHz divides evenly and duty resolution grows with the period.

## Timers and interrupts

| Peripheral | OEM use |
|---|---|
| TIM1 | ADC trigger, CC1 PWM |
| TIM2 | Generator PWM on PA0 |
| TIM3 | 2.1 ms tick for button scan and the settings-save countdown, IRQ 29 |
| TIM4 | unused |
| SysTick | busy-wait delays |
| USART, SPI, I2C, USB, IWDG | unused |

TIM3 is the only enabled peripheral interrupt. The OEM polls DMA completion.

## Stock bootloader

The bootloader is the 15 KB at 0x08000000, read out over the USB shell (SHA-256 `f1fb2c860cd260a0d7810d558214db6d6875d6ea4f0581daa8927ffdb5204051`).

At reset (0x080034EC) it starts the clocks, configures PC4 (OK) as a pulled-up input and sets PC10 to hold power. If OK reads high twice, 10 ms apart, it waits 100 ms and calls the application jump at 0x0800141C. The jump returns, and the bootloader falls through to upgrade mode, if the application's first word is not a RAM address (`(SP & 0x2FFE0000) != 0x20000000`) or its first two words both read 0xFFFFFFFF. Otherwise it disables and clears every interrupt, loads MSP and jumps to the reset vector. No RAM flag or other software request selects upgrade mode. Our firmware's `boot` shell command gets there by programming the halfword at 0x08003C02 to zero, which turns its stack pointer into 0x00005000, and then resetting.

A system reset releases PC10 and the unit powers off before the bootloader sets it again. The next POWER press, without OK, starts in upgrade mode.

After writing an image the bootloader waits 1 s, clears PC10 and then jumps to the new image if its stack pointer is valid. The power latch drops first, so the unit switches off and needs a POWER press to start the new image.

Upgrade mode accepts a file whose 8.3 extension is BIN and whose name starts with DSO. It refuses files larger than 0xC400 bytes (50,176), so an image may run to the end of flash at 0x08010000, through the OEM settings page. Writing uses the CH32 fast mode with 128-byte pages. It erases each page from 0x08003C00 up just before writing it, and never erases below 0x08003C00. The delay loop reads the DWT cycle counter at 0xE0001004, so the CH32F103 has one.

## OEM settings record

`0x08007DA4` erases page 0x0800FC00 and writes halfwords at 0x0800FE00. It runs about 525 ms after the last non-POWER key press, so every UI change costs a page erase.

| Offset | Content |
|---|---|
| 0x00 to 0x2B | Zero-offset calibration, `uint16_t[2][11]` indexed by coupling then range |
| 0x32, 0x34 | Sign and magnitude of RAM `0x20000118`, trigger level in pixels |
| 0x36, 0x38 | Sign and magnitude of RAM `0x2000011C`, vertical position in pixels |
| 0x3A | V/div index |
| 0x3C | Timebase index |
| 0x3E | Magic 21, also shown as firmware version "v2.1" |
| 0x40 | Trigger edge |
| 0x42 | Detail measurement view on or off |
| 0x44 | Generator frequency in kHz |
| 0x46 | Generator duty % |
| 0x48 | Coupling, 0 = DC, 1 = AC |
| 0x50 | Magic 0x41 |

At boot (`0x080064D8`) the OEM loads the record when both magics match. Otherwise defaults load from `0x08007A50`. A second magic at 0x0800FC50 marks a legacy-format record at 0x0800FC00, which the end of calibration writes through `0x0800794C`. Both records share one flash page, so each writer erases the other.

Atlan4's firmware stores its own settings at 0x0800F800 and leaves the OEM page alone. Reading the OEM zero-offset table on first boot would let a new firmware start calibrated.

## Confirmed on hardware

USB device mode works from the application. A CDC serial build enumerates on Linux at full speed and sustains 498 KiB/s from the scope with one 64-byte bulk buffer. D+ has a fixed pull-up on the board, since the host sees the device while the CH32's internal pull-up enable (EXTEN_CTR bit 1, 0x40023800) reads 0. Holding PA12 low for 30 ms before enabling the USB block makes the host enumerate afresh. The flash size register at 0x1FFFF7E0 reads 64 KB. The bootloader's vector table at 0x08000000 holds SP 0x20000EC0 and reset 0x08000125.

## Open items to verify on hardware

- Whether CH32F103 DMA restarts at the buffer base when a circular channel is re-enabled without rewriting CNDTR.
