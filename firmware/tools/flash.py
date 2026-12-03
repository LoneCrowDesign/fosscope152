#!/usr/bin/env python3
"""Copy a firmware image onto the DSO-152 stock bootloader drive from Linux.

The bootloader ignores the first copy made from Linux. Overwriting the file
inside the same mount triggers the flash, after which the drive drops off USB.
Unmounting between the two copies does not work, because the bootloader shows
an empty disk on every mount and the second copy is then a new file again.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time

LABEL = re.compile(r"^DSO.*BOOT$", re.IGNORECASE)
# Size guard against picking an ordinary USB stick that happens to share the label.
MAX_BYTES = 256 << 20
UDISKS_TIMEOUT = 30
TAKEN_TIMEOUT = 15
# The bootloader is still programming flash after the first copy. Overwriting
# straight away makes it drop off USB with an incomplete image.
SETTLE_S = 3
OEM_NAME = "DSO152_APP_V0.1.bin"
HERE = os.path.dirname(os.path.abspath(__file__))


def lsblk():
    out = subprocess.run(
        ["lsblk", "-J", "-b", "-o", "NAME,PATH,LABEL,TRAN,SIZE,MOUNTPOINTS,TYPE"],
        check=True, capture_output=True, text=True).stdout
    return json.loads(out)


def flatten(tree):
    """Yield (device, transport) with transport inherited from the parent disk."""
    def walk(devs, tran):
        for d in devs:
            t = d.get("tran") or tran
            yield d, t
            yield from walk(d.get("children") or [], t)
    yield from walk(tree.get("blockdevices") or [], None)


def find_drive(tree, path=None):
    hits = []
    for d, tran in flatten(tree):
        if path:
            if d.get("path") == path:
                hits.append(d)
        elif tran == "usb" and LABEL.match(d.get("label") or ""):
            hits.append(d)
    return hits


def mountpoints(d):
    return [m for m in (d.get("mountpoints") or []) if m]


def udisks(*args):
    try:
        r = subprocess.run(["udisksctl", *args, "--no-user-interaction"],
                           capture_output=True, text=True, timeout=UDISKS_TIMEOUT)
    except subprocess.TimeoutExpired:
        die(f"udisksctl {args[0]} did not answer in {UDISKS_TIMEOUT} s. Kernel "
            "writeback is probably stuck (processes in D state), reboot and retry")
    return r.returncode, (r.stdout + r.stderr).strip()


def copy(image, dest, mnt):
    """cp then sync -f, the sequence proven by hand. sync -f flushes only this
    filesystem, so stuck writeback elsewhere cannot hang it."""
    for cmd in (["cp", image, dest], ["sync", "-f", mnt]):
        try:
            subprocess.run(cmd, check=True, timeout=UDISKS_TIMEOUT)
        except subprocess.TimeoutExpired:
            die(f"{cmd[0]} did not finish in {UDISKS_TIMEOUT} s")


def gone(dev):
    return not os.path.exists(dev) or not find_drive(lsblk(), dev)


def die(msg):
    sys.exit(f"flash: {msg}")


def ask_running_firmware_to_boot():
    """If our firmware is up on USB, have it reset into upgrade mode."""
    sys.path.insert(0, HERE)
    try:
        import scope
    except ImportError:
        return
    port = scope.find_port()
    if not port:
        return
    try:
        ok, err = scope.Scope(port).command("boot", echo=lambda line: None)
    except (OSError, TimeoutError) as e:
        print(f"{port}: boot command failed, {e}")
        return
    if ok:
        print(f"Asked the firmware on {port} to enter the bootloader.")
    else:
        print(f"{port}: boot refused, {err}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("image", nargs="?",
                    default=os.path.join(HERE, "..", "build", "fosscope.bin"))
    ap.add_argument("--device", help="block device to use instead of searching by label")
    ap.add_argument("--wait", type=float, default=30,
                    help="seconds to wait for the drive to appear (default 30)")
    ap.add_argument("--name", default=OEM_NAME,
                    help=f"file name on the drive (default {OEM_NAME})")
    ap.add_argument("-y", "--yes", action="store_true", help="skip the confirmation")
    a = ap.parse_args()
    sys.stdout.reconfigure(line_buffering=True)

    image = os.path.abspath(a.image)
    if not os.path.isfile(image):
        die(f"{image} not found, run make first")
    subprocess.run([sys.executable, "-I", os.path.join(HERE, "check_image.py"), image],
                   check=True)

    if not find_drive(lsblk(), a.device):
        ask_running_firmware_to_boot()

    deadline = time.monotonic() + a.wait
    told = False
    while True:
        hits = find_drive(lsblk(), a.device)
        if hits or time.monotonic() >= deadline:
            break
        if not told:
            print("Waiting for the DSO BOOT drive. Hold OK, press POWER, then connect USB.")
            told = True
        time.sleep(1)

    if not hits:
        die("no DSO BOOT drive found" if not a.device else f"{a.device} not found")
    if len(hits) > 1:
        die("several candidate drives, pick one with --device: "
            + ", ".join(h["path"] for h in hits))
    drive = hits[0]
    dev, label, size = drive["path"], drive.get("label") or "", int(drive.get("size") or 0)
    if not LABEL.match(label):
        die(f"{dev} is labelled {label!r}, not DSO BOOT")
    if size > MAX_BYTES:
        die(f"{dev} is {size >> 20} MiB, too big to be the bootloader drive")

    print(f"Drive  {dev}  {label!r}  {size // 1024} KiB")
    print(f"Image  {image}  {os.path.getsize(image)} bytes")
    if not a.yes and input("Write it? [y/N] ").strip().lower() != "y":
        die("cancelled")

    mnts = mountpoints(drive)
    if not mnts:
        rc, out = udisks("mount", "-b", dev)
        if rc:
            die(f"mount failed: {out}")
        mnts = mountpoints(find_drive(lsblk(), dev)[0])
    mnt = mnts[0]
    dest = os.path.join(mnt, a.name)

    copy(image, dest, mnt)
    print(f"Wrote {dest}, overwriting it in {SETTLE_S} s")
    time.sleep(SETTLE_S)
    copy(image, dest, mnt)

    deadline = time.monotonic() + TAKEN_TIMEOUT
    while not gone(dev):
        if time.monotonic() >= deadline:
            udisks("unmount", "-b", dev)
            die(f"the drive is still there after {TAKEN_TIMEOUT} s, so the bootloader "
                "did not take the image. Power cycle into DSO BOOT and retry")
        time.sleep(0.5)
    print("The bootloader took the image and left USB. Unplug, then press POWER.")

if __name__ == "__main__":
    main()
