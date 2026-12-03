# Flashing Instructions

## Windows

Untested, pretty sure you can just drag and drop to the folder in bootloader mode

## Mac

Untested, pretty sure you can just drag and drop to the folder in bootloader mode

## Linux

The stock DSO152 bootloader does not support reflashing from Linux because it is stupid and does not correctly detect a finished copy on linux. If you copy the same file a second time a few seconds later and overwrite the first without unmounting in between, it will flash successfully. This works for the stock firmware and for custom images.

### Steps

1. Hold OK and press POWER, then connect USB. A drive labelled DSO BOOT appears. Letting the desktop automount it is fine.
2. From `firmware/`, run `make flash` to install a fosscope build, or `python3 tools/flash.py path/to/DSO152_APP_V0.1.bin` to go back to stock. If fosscope is already running, `make flash` enters the bootloader itself (using the software activated bootloader feature), so step 1 can be skipped. The script just does the manual steps in one go, you can drag and drop manually but will need to do it twice with the stock bootloader issue on linux.
3. About 2 s after the overwrite the drive disappears from USB and the scope switches itself off. If it does not switch off, the bootloader did not accept the image or disconnected partway through the copy.
4. Unplug USB and press POWER.

The manual steps are:

```bash
cp DSO152_APP_V0.1.bin "/media/$USER/DSO BOOT/"
sync
sleep 3
cp DSO152_APP_V0.1.bin "/media/$USER/DSO BOOT/"
sync
```

The file manager works too if you drop the file twice and accept the overwrite. Name the file `DSO152_APP_V0.1.bin`, the OEM bootloader only takes a `.BIN` file whose name starts with DSO up to 50,176 bytes.

### Whyyyyyyyyy

The bootloader fakes a FAT12 disk with 2048-byte sectors without a filesystem state. Every mount reads back an empty disk holding `Readme.TXT`. It works out the firmware from the writes as they arrive, and on Linux it acts on the overwrite, not on the first copy.

The bootloader needs a few seconds to program flash after the first copy. Overwriting straight away still makes the drive drop off USB, so it looks like success, but the image is incomplete and won't boot. Wait about 3 s between the copies if doing the flash manually.

Unmounting between the two copies will not work. After a remount the drive looks empty again, so the second copy is a new file instead of an overwrite.

### What does not work

- A single copy, with or without `sync`, on a normal or `-o sync` mount.
- Two copies with an unmount in between.
- Raw sector writes to `/dev/sdX` in the order Windows uses, with or without a SCSI eject afterwards.

### Troubleshooting

- **Drive drops off but nothing boots** The overwrite came too soon. Flash again with the 3 s gap.
- **Drive stays connected** The bootloader did not take the image. Power cycle into DSO BOOT and flash again.
- **Garbled upgrade screen** A failed or partial flash scrambles the text on the upgrade screen. It clears once a full image goes in.
- **Stuck in upgrade mode** POWER alone brings up the upgrade screen when the bootloader has no app it will start. Flash the stock image to recover. Flashing never writes the bootloader itself, so this always works.
- **Copy or mount hangs** Old failed copies can leave kernel writeback stuck, with `sync` in D state in `ps -eo stat,cmd`. Only a full reboot clears it.
