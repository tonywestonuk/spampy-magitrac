# Where this code comes from

The SQ-80 engine in this folder (`firmware/src/sq80/`, `firmware/src/eng_sq80.c`) is a port of
**SQ8L 0.91b**, Siegfried Kullmann's free Ensoniq SQ-80 emulation (2006–2008), by way of the
**sq8l-revival** project (https://github.com/sq8l-revival/SQ8L), which rebuilt SQ8L's engine in C++
from the original binary.

- The DSP here is translated from sq8l-revival's `src/engine/` and its data tables from
  `src/engine/data/`. That material carries **no licence**: sq8l-revival publishes it "for
  preservation only", © Siegfried Kullmann and, for the SQ-80 data, Ensoniq. It is included here
  in good faith, free of charge, with this credit, for a personal instrument.
- Changes for the FM-1: the per-sample maths runs in single precision (the FM-1's FPU has no
  double), so the output is close to SQ8L's but not bit-exact; voices are driven by SPAMPY's
  voice allocation; waves and programs are fetched from the Magitrac server.
- **Not in this repository:** the SQ-80 wave ROM and the factory programs. They live on the
  Magitrac server's SD card and are sent to the FM-1 on demand.

If any rights holder asks, this port will be replaced by a clean-room engine written from
sq8l-revival's MIT-licensed documentation (`docs/modules/`), or removed.
