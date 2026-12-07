#!/usr/bin/env python3
"""(Magitrac build) the SQ-80 files for the Magitrac server's SD card, from an sq8l-revival checkout.
Usage: gen_sd.py <SQ8L checkout> <out dir>  ->  waverom.bin (256 KiB), banks.bin (168 x 540-byte program
records: bank D's 40 SQ-80 programs, then bank C's 128 SQ8L programs), names.txt (one name a line, same order).
Copy the three to /sq80/ on the card. This data has no licence (see firmware/src/sq80/PROVENANCE.md): it
never goes into a repository."""
import re, sys
from pathlib import Path
src = Path(sys.argv[1]) / "src/engine/data"; out = Path(sys.argv[2]); out.mkdir(parents=True, exist_ok=True)
def arrays(text):
    for m in re.finditer(r"const\s+uint8_t\s+(k\w+)((?:\[\d+\])+)\s*=\s*(\{.*?\n\});", text, re.S):
        yield m.group(1), [int(x) for x in re.findall(r"(?<![\w/])\d+", re.sub(r"//[^\n]*", "", m.group(3)))]
rom = dict(arrays((src / "WaveRomData.cpp").read_text()))["kWaveRom"]
assert len(rom) == 0x40000, len(rom)
(out / "waverom.bin").write_bytes(bytes(rom))
fb = (src / "FactoryBanks.cpp").read_text()
banks = dict(arrays(fb))
names = re.findall(r"^\s*//\s*\d+\s+(.+?)\s*$", fb, re.M)
c, d = banks["kFactoryBankC"], banks["kFactoryBankD"]
assert len(c) == 128 * 540 and len(d) == 40 * 540 and len(names) == 168, (len(c), len(d), len(names))
(out / "banks.bin").write_bytes(bytes(d + c))
(out / "names.txt").write_text("\n".join(names[128:] + names[:128]) + "\n")
print("wrote %s: waverom.bin %d B, banks.bin %d B (40 SQ-80 + 128 SQ8L), names.txt" % (out, len(rom), len(d) + len(c)))
