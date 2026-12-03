# fosscope152

Turn your $30 scope into a $300 scope! Open source replacement firmware for the FNIRSI DSO-152 pocket oscilloscope which unlocks major functional improvements including serial over USB, an advanced web interface, and improved calibration/accuracy.

[Simulated Demo](https://lonecrowdesign.github.io/fosscope152/?demo)

[Full tool (requires flashed scope)](https://lonecrowdesign.github.io/fosscope152/)

![The fosscope web bench with live trace](assets/screenshots/web-hero-basic.png)

_The web bench with a live trace_

## Background

The DSO-152 is a cheap one-channel scope with CH32F103 microcontroller and an analog front end. It's a great cheap beginner oscilloscope, but its maximum potential is severely limited by the shoddy OEM firmware provided.

fosscope152 replaces the stock firmware without modifying the OEM bootloader. This is a reversible upgrade which you can replace with stock firmware at any time.

## What it does

- **Web Bench** Provides a local browser interface for scope control, advanced charting, configuration and data capture.
- **USB Serial** Adds a serial shell for live data streaming, status, screenshots, and device control
- **Refined Calibration** Calibrated ranges from 10 mV to 20 V, improved zeroing per band, configurable triggers with holdoff, noise reject, and more.
- **Signal Generator** A square-wave generator on the CAL terminal from 1 Hz to 1 MHz, eight waveform slots in flash
- **Improved Onboard Control** Access to advanced settings and configurations, as well as live status and raw data feedback

![The scope's trace, settings, signal generator and About screens](assets/screenshots/device-grid.png)

_On-device menus and modes_

![Measurements, cursors, spectrum, trend and histogram cards in the web bench](assets/screenshots/web-grid-stacked.png)

_Live measurements, cursors, spectrum, trend and histogram in the web bench_

[docs/features.md](docs/features.md) lists every feature in detail.

## Quick start

Building needs `arm-none-eabi-gcc` and Python 3. Run these from `firmware/`.

```bash
make
```

```bash
make flash
```

`make flash` puts the scope into its bootloader if fosscope is already running, otherwise hold OK and press POWER first. Then press POWER when it says so. 
[docs/basic-instructions.md](docs/basic-instructions.md) has the full install steps, how to go back to stock, and how to use the scope and web app. 
[docs/roll-your-own.md](docs/roll-your-own.md) covers building from source
[docs/usb-serial.md](docs/usb-serial.md) has the USB shell commands.

For the web lab, serve the page from the repo root and open http://localhost:8017 in Chrome, Chromium or Edge.

```bash
python3 web/serve.py
```

## Safety and limits

The probe's ground clip, the shell of the USB-C socket, and the battery's negative terminal are one common ground.

- **Ground clip is PC ground** With USB plugged in, the clip sits at the PC's ground. Clip it only to the circuit's own ground. On a circuit that shares that ground (USB-powered board or a bench supply with an earthed negative) the clip on any other node will short that node to ground through the USB cable.
- **Keep off mains** OEM manual says don't test mains voltage while charging. Don't fry your PC by testing mains while connected (shared ground).
- **Input limits** The manual says ±40 V with a ×1 probe and ±400 V with ×10. The ×10 setting on the settings page only rescales the readout, so the switch on the probe has to be on ×10 as well.
- **CAL is a bare pin** It is PA0 on the microcontroller (0 -> 3.3 V max). Use it as a source into the probe or a light load or you'll burn it out.

## Repo Structure

| Path | Contents |
|---|---|
| `firmware/` | The firmware, flashing and shell scripts |
| `web/` | The web console |
| `docs/` | User guides and instructions |
| `reference/` | Resources and links |

Start with [docs/hardware-map.md](docs/hardware-map.md) for pins and peripherals.

## Credits

- **@davidgiven** [dso152-breakout](https://github.com/davidgiven/dso152-breakout) for documenting the LCD bus and the SWD pads
- **@Atlan4** [Atlan4](https://github.com/Atlan4/DSO152-custom-firmware/tree/main) for details on the USB bootloader and redrawn schematic
- **@rtestardi** [Flea-Scope](https://rtestardi.github.io/pages/) is the inspiration for the web lab (and a fantastic alternative to the DSO152)

## License

fosscope152 is released under the GNU General Public License v3.0, in [LICENSE](LICENSE), with the additional terms below. The fonts in `web/fonts` keep their SIL Open Font License, included in the folders.

### Name and logo

The GPL does not cover the Lone Crow logo, and Lone Crow Design keeps all rights to it.

Under section 7(e) of the GPL, the license grants no trademark rights to the Lone Crow Design name or logo. A modified version you distribute must replace the logo wherever it appears, and must rename the Lone Crow skins. Keep the copyright notices that credit Lone Crow Design, as the GPL requires.
