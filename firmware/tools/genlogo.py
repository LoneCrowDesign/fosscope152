"""Convert a black-on-white logo into a run-length C table, inverted so the
dark parts light up on the black screen.

Takes the image, the output size in pixels, the C file to write and the
symbol name, logo unless given.

Runs alternate off and on, starting off, over the pixels in row order. A
zero-length run of the other colour splits any run longer than 255.
"""
import sys

from PIL import Image

src, size, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
name = sys.argv[4] if len(sys.argv) > 4 else 'logo'
img = Image.open(src).convert('L').resize((size, size), Image.LANCZOS)
on = [p < 128 for p in img.getdata()]

runs, cur, n = [], False, 0
for bit in on:
    if bit == cur:
        n += 1
        continue
    runs.append(n)
    cur, n = bit, 1
runs.append(n)

data = []
for r in runs:
    while r > 255:
        data += [255, 0]
        r -= 255
    data.append(r)

with open(out, 'w') as f:
    f.write(f'/* Generated from {src.split("/")[-1]} by tools/genlogo.py. */\n')
    f.write('#include "logo.h"\n\n')
    f.write(f'const struct logo {name} = {{ {size}, {size}, {len(data)}, (const uint8_t[]){{\n')
    for i in range(0, len(data), 16):
        f.write('    ' + ', '.join(str(b) for b in data[i:i + 16]) + ',\n')
    f.write('} };\n')
print(f'{size}x{size}, {len(data)} bytes')
