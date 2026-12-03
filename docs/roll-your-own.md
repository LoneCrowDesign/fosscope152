# Roll your own

Building fosscope from source and flashing it to the scope. fosscope installs through the stock DSO BOOT USB bootloader and does not write the bootloader itself. [hardware-map.md](hardware-map.md) has the pins, peripherals and memory map.

## Requirements

- **Toolchain** `arm-none-eabi-gcc`, with its `objcopy` and `size`. Set `CROSS` to use a different prefix, such as `make CROSS=/opt/arm/bin/arm-none-eabi-`.
- **Python 3** Standard library only.
- **Linux for `make flash`** `tools/flash.py` uses `udisksctl` and `lsblk`. On other systems, copy the image by hand as described under [Flashing by hand](#flashing-by-hand).

## Build

Run from `firmware/`.

```bash
make
```

`make` compiles every file in `src/` and writes `build/fosscope.bin`, with an ELF and a map file beside it. It then runs `tools/check_image.py`, which rejects an image whose vector table, stack pointer or size wouldn't work at 0x08003C00, or that would reach the waveform pages at 0x0800E400. The build treats warnings as errors.

`make clean` removes `build/`.

## Flash

```bash
make flash
```

1. **Enter the bootloader** If fosscope is running with USB connected, `make flash` sends it the `boot` command and the scope switches off. Press POWER once. Otherwise, or on stock firmware, hold OK and press POWER. The scope shows its upgrade screen and a DSO BOOT drive appears, USB ID 0483:002a.
2. **Copy** The script finds the drive, copies the image onto it as `DSO152_APP_V0.1.bin`, and copies it again over the same file 3 s later. The bootloader flashes on the overwrite and drops off USB, which the script waits for.
3. **Start** The scope switches off once the bootloader writes the image. Press POWER to start the new firmware.

Saved settings, zero calibration and waveform memory survive a flash, because the bootloader only erases the pages the image covers.

### Going back to stock

Download `DSO152_APP_V0.1.bin` from FNIRSI's [manuals and firmware page](https://www.fnirsi.com/pages/manuals-firmwares?category=digital-oscilloscope) and check it against the hash in [reference/README.md](../reference/README.md). Enter the bootloader as above, then run this from `firmware/`.

```bash
python3 tools/flash.py path/to/DSO152_APP_V0.1.bin
```

### Flashing by hand

On Linux, a single file manager copy onto the DSO BOOT drive does nothing. Copy the image as `DSO152_APP_V0.1.bin`, wait 3 s, then copy it again over the same file before unmounting. Unmounting between the copies fails, because the bootloader presents an empty disk on every mount.

FNIRSI documents the update for Windows 10 only. [flashing.md](flashing.md) has the full procedure and failure signs.

### Troubleshooting

If `make flash` reports that udisksctl did not answer, kernel writeback is stuck from an earlier failed copy. Check with `ps -eo stat,cmd | grep '^D'`, then reboot and retry. A Windows copy is the fallback.

## Bring-up aids

- **Startup bars** Startup paints the screen magenta and adds a white bar after each init step, so a hang shows how far it got.
- **Fault screen** A crash shows a red screen with the faulting PC and fault registers.
- **About screen readings** Raw ADC channels 0, 2, 7 and 17 check channel selection. PA0 reads about 0 with the generator stopped, PA2 about 4095 from 500 mV/div up and 0 below, and VREFINT about 1485.
- **USB shell** [usb-serial.md](usb-serial.md) covers the commands, including `peek`, `poke` and raw ADC reads.
- **Bring-up screen** `src/hello.c` holds the original screen with button tiles, colour bars and USB counters. It sits outside the MODE cycle, so the linker leaves it out.
- **Boot logo** `tools/genlogo.py` makes `src/logo.c` from `assets/lonecrow.png`.
- **Web app** `web/serve.py` at the repo root has the browser check for newer files on every load, so a reload picks up edits to the page.

## Source layout

| Path | Contents |
| --- | --- |
| `src/startup.c` | Vector table and reset entry |
| `src/main.c` | Init steps and the screen loop |
| `src/board.c` | Power hold, clocks, GPIO, buttons, ADC, front-end switching |
| `src/usb.c` | USB CDC serial device, interrupt driven |
| `src/shell.c` | Command shell on the serial port |
| `src/scope.c` | Triggered trace screen |
| `src/acq.c` | Timer-paced DMA capture and the CAL generator |
| `src/range.c` | Range gain bench |
| `src/gen.c` | Signal generator screen |
| `src/about.c` | About screen, live readings and the zero table |
| `src/hello.c` | Bring-up screen, out of the MODE cycle |
| `src/menu.c` | Settings page and zero calibration |
| `src/wave.c` | Waveform memory, its flash records and its screen |
| `src/settings.c` | Saved settings, appended as records across two flash pages |
| `src/flash.c` | Erase and write, limited to the waveform and settings pages |
| `src/fmt.c` | Number to text |
| `src/splash.c` | Boot screen and the run-length logo decoder |
| `src/lcd.c` | ST7789 parallel driver and text |
| `src/font6x10.c` | Generated from X11 misc-fixed 6x10 by `tools/genfont.py` |
| `ld/app.ld` | Flash and RAM layout |
| `tools/flash.py` | Copies an image onto the DSO BOOT drive so the bootloader takes it |
| `tools/check_image.py` | Checks an image fits and starts at 0x08003C00 |
| `tools/scope.py` | Runs shell commands and saves screenshots |
