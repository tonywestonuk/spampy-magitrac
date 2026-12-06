# (Magitrac build) the FM-1's battery, over USB.
#   fm1_batt.py            the raw reading now (F0 7D 4D 47 02 F7 -> F0 7D 4D 47 02 lo hi F7), and its voltage
#   fm1_batt.py 4.17       ... and the MG_BATT_FS_MV (ui_studio.c) that would make it that voltage (a multimeter on the
#                          cell, or ~4.18 for a cell just charged full)
#   fm1_batt.py log        its last 2 minutes, a line a second (F0 7D 4D 47 02 01 F7): what it read before USB came,
#                          and after.  Mean / lowest / highest of each second's readings, and what USB was doing.
#   fm1_batt.py burn       the battery burner on (every key lit, the screen redrawn flat out, spare CPU spent): run it,
#                          unplug, play nothing.  Any button or key ends it, as do a restart, any other SysEx (an
#                          update), the cell at 3.50 V and 8 hours.  BURN shows in the header while it runs.
#   fm1_batt.py stop       the burner off
# Input by callback: polling it with iter_pending() missed the reply.  Needs the Bash sandbox off (CoreMIDI).
import sys, time, mido

FS_MV = 7115
PCT_MV = [3400, 3680, 3740, 3770, 3790, 3820, 3870, 3920, 3980, 4060, 4200]   # ui_studio.c batt_pct: 0, 10 .. 100 %


def volts(raw):
    return raw * FS_MV / 1023 / 1000


def pct(mv):
    for i, m in enumerate(PCT_MV):
        if mv < m:
            return 0 if i == 0 else (i - 1) * 10 + (mv - PCT_MV[i - 1]) * 10 / (m - PCT_MV[i - 1])
    return 100


def ask(data, done, wait=2.0):
    port = next((n for n in mido.get_input_names() if 'FELUCCA' in n.upper() or 'FM-1' in n.upper()), None)
    if not port or port not in mido.get_output_names():
        sys.exit(f"no FM-1 MIDI port: {mido.get_input_names()}")
    got = []
    i = mido.open_input(port, callback=lambda m: got.append(list(m.data)) if m.type == 'sysex' else None)
    o = mido.open_output(port)
    time.sleep(1.0)                               # CoreMIDI may drop a message sent just after opening
    o.send(mido.Message('sysex', data=data))
    t = time.time()
    while time.time() - t < wait and not done(got):
        time.sleep(0.02)
    i.close(); o.close()
    return got


def now(want_v):
    got = ask([0x7D, 0x4D, 0x47, 0x02], lambda g: any(len(d) == 6 for d in g))
    for d in got:
        if d[:4] == [0x7D, 0x4D, 0x47, 0x02] and len(d) == 6:
            raw = d[4] | d[5] << 7
            print(f"raw {raw}  ->  {volts(raw):.3f} V  ({pct(volts(raw) * 1000):.0f} %, MG_BATT_FS_MV {FS_MV})")
            if want_v and raw:
                print(f"for {want_v:.3f} V: MG_BATT_FS_MV {round(want_v * 1000 * 1023 / raw)}")
            return
    sys.exit("no reply in 2 s")


def log():
    def frames(g):
        return [d for d in g if d[:5] == [0x7D, 0x4D, 0x47, 0x02, 0x01] and len(d) >= 8]

    def complete(g):
        f = frames(g)
        return bool(f) and len({d[5] for d in f}) == f[0][6]

    f = frames(ask([0x7D, 0x4D, 0x47, 0x02, 0x01], complete, 4.0))
    if not f:
        sys.exit("no reply in 4 s (an FM-1 without the battery log answers only the plain query)")
    if not complete(f):
        print(f"(only {len({d[5] for d in f})} of {f[0][6]} parts arrived)")
    slots = []
    for d in sorted({d[5]: d for d in f}.values(), key=lambda d: d[5]):
        b = d[8:]
        for j in range(d[7]):
            s = b[j * 7:j * 7 + 7]
            if len(s) < 7:
                break
            slots.append(((s[0] | s[1] << 7) / 4, s[2] | s[3] << 7, s[4] | s[5] << 7, s[6]))
    if not slots:
        print("the log is empty (it fills a slot a second from boot)")
        return
    lo = min(volts(s[1]) for s in slots)
    hi = max(volts(s[2]) for s in slots)
    span = max(hi - lo, 0.01)
    print(f"{len(slots)} s, oldest first.  USB: PC = a computer has it, susp = bus asleep / unplugged, "
          f"off = USB stopped (the link), LINK = USB-C link up, BURN = the burner on, CHG = the voltage says plugged in (the bolt)")
    print("   t      mean    low     high     %    USB")
    last = None
    for k, (mean, low, high, fl) in enumerate(slots):
        t = k - len(slots)
        state = ' '.join(x for x, bit in (('PC', 1), ('susp', 2), ('LINK', 8), ('BURN', 16), ('CHG', 32)) if fl & bit)
        if not fl & 4:
            state = (state + ' off').strip()
        state = state or '-'
        mark = '  <<' if last is not None and state != last else ''
        last = state
        v = volts(mean)
        bar = '#' * int(round((v - lo) / span * 30))
        print(f"{t:5d}s  {v:.3f}  {volts(low):.3f}  {volts(high):.3f}  {pct(v * 1000):3.0f}  {state:<19}{bar}{mark}")


def burn(on):
    got = ask([0x7D, 0x4D, 0x47, 0x02, 0x02 if on else 0x03],
              lambda g: any(d[:5] == [0x7D, 0x4D, 0x47, 0x02, 0x02] and len(d) == 6 for d in g))
    for d in got:
        if d[:5] == [0x7D, 0x4D, 0x47, 0x02, 0x02] and len(d) == 6:
            print("the burner is " + ("ON: unplug and leave it; any key stops it" if d[5] else "off"))
            return
    sys.exit("no reply in 2 s (an FM-1 older than FM-1_994 has no burner)")


if len(sys.argv) > 1 and sys.argv[1] == 'log':
    log()
elif len(sys.argv) > 1 and sys.argv[1] in ('burn', 'stop'):
    burn(sys.argv[1] == 'burn')
else:
    now(float(sys.argv[1]) if len(sys.argv) > 1 else None)
