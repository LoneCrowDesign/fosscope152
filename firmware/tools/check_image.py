"""Reject an application image that the stock bootloader could not run safely.

The image must start with a vector table for 0x08003C00, fit below the
waveform pages, and keep its stack inside the 20 KB of RAM.
"""
import struct
import sys

BASE = 0x08003C00
LIMIT = 0x0800E400
RAM = (0x20000000, 0x20005000)

data = open(sys.argv[1], 'rb').read()
sp, reset = struct.unpack_from('<II', data)
errors = []
if not RAM[0] < sp <= RAM[1]:
    errors.append('initial SP 0x%08x outside RAM' % sp)
if not reset & 1:
    errors.append('reset vector 0x%08x lacks the Thumb bit' % reset)
if not BASE <= (reset & ~1) < BASE + len(data):
    errors.append('reset vector 0x%08x outside the image' % reset)
if BASE + len(data) > LIMIT:
    errors.append('image ends at 0x%08x, past 0x%08x' % (BASE + len(data), LIMIT))

if errors:
    sys.exit('check_image: ' + '; '.join(errors))
print('check_image: ok, %d bytes (%.1f%% of %d), SP 0x%08x, reset 0x%08x'
      % (len(data), 100.0 * len(data) / (LIMIT - BASE), LIMIT - BASE, sp, reset))
