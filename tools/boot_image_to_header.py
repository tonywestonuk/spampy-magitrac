"""Convert a 240x240 24-bit BMP into the FM-1's 16-colour RLE boot splash."""
import struct, sys
from PIL import Image
src, dst = sys.argv[1:3]
b = open(src, 'rb').read()
off = struct.unpack_from('<I', b, 10)[0]
w, hs, depth = struct.unpack_from('<ii', b, 18)[0], struct.unpack_from('<i', b, 22)[0], struct.unpack_from('<H', b, 28)[0]
h, row = abs(hs), (w * 3 + 3) & ~3
if b[:2] != b'BM' or (w, h, depth) != (240, 240, 24): raise SystemExit('need a 240x240 24-bit BMP')
# Index 0 is transparent/black in splash.c.  Quantise the image into the
# remaining 15 slots so the boot image retains its own sky, neon, sun and car
# colours instead of forcing every image through the old five-colour palette.
img = Image.open(src).convert('RGB')
q = img.quantize(colors=15, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
raw = q.getpalette()
used = sorted(q.getcolors(), reverse=True)
pal = [(0, 0, 0)]
for _, index in used:
    colour = tuple(raw[index * 3:index * 3 + 3])
    if colour != (0, 0, 0) and colour not in pal:
        pal.append(colour)
while len(pal) < 16:
    pal.append((0, 0, 0))
pal = pal[:16]
# Use the dithered palette indexes directly.  This spreads unavoidable colour
# transitions across adjacent pixels instead of leaving hard rectangular bands
# in the dark sky of a 16-colour FM-1 boot image.
index_map = {index: pal.index(tuple(raw[index * 3:index * 3 + 3])) if tuple(raw[index * 3:index * 3 + 3]) in pal else 0
             for index in range(256)}
px = [index_map[index] for index in q.getdata()]
rle=[]; i=0
while i < len(px):
    j=i+1
    while j < len(px) and px[j] == px[i] and j-i < 16: j+=1
    rle.append(((j-i-1)<<4)|px[i]); i=j
def rgb565(c):
    r, g, b = c
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
head=['/* Custom 16-colour boot splash. */','#pragma once','#include <stdint.h>','#define SLOOP_SPLASH_W 240','#define SLOOP_SPLASH_H 240',
      'static const uint16_t SLOOP_SPLASH_PAL[16] = {' + ', '.join(f'0x{rgb565(c):04X}' for c in pal) + '};',f'static const uint8_t SLOOP_SPLASH_RLE[{len(rle)}] = {{']
head += ['    '+', '.join(map(str,rle[i:i+24]))+',' for i in range(0,len(rle),24)]
open(dst,'w').write('\n'.join(head+['};','']))
print(f'boot splash: {len(rle)} B RLE')
