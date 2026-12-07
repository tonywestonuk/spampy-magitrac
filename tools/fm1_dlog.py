# (Magitrac build) the FM-1's debug log (firmware/src/dlog.c, MG_DLOG), over USB.
#   fm1_dlog.py            the copy in flash: saved when the USB-C link to the server went down (the cable out)
#   fm1_dlog.py ram        the log as it is now (RAM: it survives the cable swap, not a power-off)
#   fm1_dlog.py clear      empty it (a fresh start before a test)
#   fm1_dlog.py save       copy it to flash now
#   fm1_dlog.py -f FILE    print a dump saved before (every read writes /tmp/fm1_dlog_<src>.bin)
# Notes, the pedal, every voice started / released / ended / taken (the voice budget, the overload's shed, the SQ-80's
# slots), the CPU every 250 ms while a voice sounds, the link's state. Needs the Bash sandbox off (CoreMIDI).
import struct, sys, time

HDR = 48
N0, N1 = 330, 176
NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']
LINK = {0: 'off', 1: 'armed', 2: 'UP'}
STAGE = {0: 'off', 1: 'attack', 2: 'sustain', 3: 'release', 4: 'given up'}
ENG = {13: 'PROPHET', 15: 'SQ-80'}


def nn(n):
    return f"{NAMES[n % 12]}{n // 12 - 1}({n})"


def pv(x):
    return f"t{(x >> 4) + 1}.v{x & 15}"


def ask(src):
    import mido
    port = next((n for n in mido.get_input_names() if 'FELUCCA' in n.upper() or 'FM-1' in n.upper()), None)
    if not port or port not in mido.get_output_names():
        sys.exit(f"no FM-1 MIDI port: {mido.get_input_names()}")
    got = []
    i = mido.open_input(port, callback=lambda m: got.append(list(m.data)) if m.type == 'sysex' else None)
    o = mido.open_output(port)
    time.sleep(1.0)                               # CoreMIDI may drop a message sent just after opening
    o.send(mido.Message('sysex', data=[0x7D, 0x4D, 0x47, 0x02, 0x04, src]))
    t = time.time()

    def frames():
        return [d for d in got if d[:5] == [0x7D, 0x4D, 0x47, 0x02, 0x04] and len(d) >= 7]

    while time.time() - t < 6.0:
        f = frames()
        if src >= 2 and any(d[5] == 0x7F for d in f):
            break
        if f and f[0][5] != 0x7F and len({d[5] for d in f}) == f[0][6]:
            break
        time.sleep(0.02)
    i.close(); o.close()
    return frames()


def unpack(frames):
    parts = {}
    for d in frames:
        k, body, out = d[5], d[7:], bytearray()
        j = 0
        while j < len(body):
            top, grp = body[j], body[j + 1:j + 8]
            for q, b in enumerate(grp):
                out.append(b | ((top >> q) & 1) << 7)
            j += 1 + len(grp)
        parts[k] = bytes(out)
    n = frames[0][6]
    missing = [k for k in range(n) if k not in parts]
    if missing:
        print(f"(frames missing: {missing}: those records read as zero)")
    return b''.join(parts.get(k, bytes(112)) for k in range(n))[:4096]


def records(blob):
    h = struct.unpack_from('<12I', blob, 0)
    magic, ver, ms, shed, kills, late, max_us, w0, w1, saves = h[:10]
    if magic != 0x31474C44:
        sys.exit("no log there (flash: never saved yet, or erased)" if blob[:4] == b'\xff' * 4 else
                 f"not a log (magic {magic:#x})")
    out = []
    for base, n, w, ring in ((HDR, N0, w0, 'main'), (HDR + N0 * 8, N1, w1, 'irq')):
        cnt = min(w, n)
        first = w % n if w >= n else 0
        for k in range(cnt):
            off = base + ((first + k) % n) * 8
            t, a, b, c, d = struct.unpack_from('<I4B', blob, off)
            if t == 0:
                continue
            out.append((t >> 8, k, ring, t & 255, a, b, c, d))
    # 24-bit milliseconds: each relative to the header's time (negative: before it), across the wrap
    now = ms & 0xFFFFFF
    out = [((((r[0] - now) + (1 << 23)) % (1 << 24)) - (1 << 23),) + r[1:] for r in out]
    out.sort(key=lambda r: (r[0], r[2] != 'irq', r[1]))
    return dict(ms=ms, shed=shed, kills=kills, late=late, max_us=max_us, w0=w0, w1=w1, saves=saves), out


def describe(ty, a, b, c, d):
    if ty == 1:
        return "BOOT (the log starts)"
    if ty == 2:
        return f"IN on    track {a + 1} {nn(b)} vel {c}" + (f"  [{ENG.get(d, 'engine ' + str(d))}]")
    if ty == 3:
        return f"IN off   track {a + 1} {nn(b)}" + ("  (waits: pedal down)" if c else "")
    if ty == 4:
        return f"PEDAL    track {a + 1} {'DOWN' if b else 'up'}"
    if ty == 5:
        return f"RESTRIKE track {a + 1} {nn(b)} (played again under the pedal)"
    if ty == 6:
        return f"** SHED  {pv(a)} {nn(b)}  -- overload: the two halves before ran {c}% and {d}% of their time"
    if ty == 7:
        kind = {1: "budget full: its own voice restarted for", 2: "budget full: given up for track",
                3: "all its voices busy: taken for"}.get(d, f"kind {d}")
        return f"** STEAL {pv(a)} {nn(b)}  -- {kind} " + (str(c + 1) if d == 2 else nn(c))
    if ty == 8:
        return f"voice on  {pv(a)} {nn(b)}  ({c} sounding)" + ("  [it was sounding: restarted]" if d else "")
    if ty == 9:
        return f"voice rel {pv(a)} {nn(b)}  ({STAGE.get(c, c)})"
    if ty == 10:
        return f"voice end {pv(a)} {nn(b)}  (last seen: {STAGE.get(c, c)}" + (", STILL HELD)" if d else ")")
    if ty == 11:
        return f"cpu  max half {a}%  mean {b}%  voices {c}" + (f"  core-1 wait {d}%" if d else "")
    if ty == 12:
        return f"** LATE {a} half(s): the audio overran"
    if ty == 13:
        return f"LINK {LINK.get(b, b)} -> {LINK.get(a, a)}"
    if ty == 14:
        return "SAVE (copied to flash)"
    if ty == 15:
        return "CLEAR"
    if ty == 16:
        how = {1: "a free slot", 2: "a slot TAKEN from a sounding voice", 3: "its last note had ended: from nothing",
               4: "its key again: on from where it is", 5: "waits a block (the old note fades)"}.get(c, f"how {c}")
        return f"sq80 slot {a} {nn(b)} track {d + 1}: {how}"
    if 17 <= ty <= 23:
        x, y = a | b << 8, c | d << 8
        if ty == 17:
            return f"prof SQ-80 voice: oscillators {cyc(x)}, filter {cyc(y)}  (per voice-sample)"
        if ty == 18:
            return f"prof SQ-80 voice: control updates {cyc(x)}, amp+rest {cyc(y)}  (per voice-sample)"
        if ty == 19:
            return f"prof SQ-80 glue around the voice {cyc(x)} per voice-sample; voices sounding {y / 64:.2f} (mean)"
        if ty == 20:
            return f"prof mix: core 0's parts {cyc(x, True)}, FX buses {cyc(y, True)}  (per output sample)"
        if ty == 21:
            return f"prof mix: before the parts {cyc(x, True)}, master+limiter after the FX {cyc(y, True)}  (per output sample)"
        if ty == 22:
            return f"prof worst half: {a}% of its time = SQ-80 {b}%, core 0's parts {c}% (SQ-80 within), FX+after {d}%"
        if ty == 23:
            return f"prof a timer read {x / 64 * 15:.0f} cycles; an SQ-80 note start {y * 15} cycles ({y / 24:.0f} us)"
    return f"type {ty}: {a} {b} {c} {d}"


SAMPLE_TICKS = 24e6 / 44100                       # TIMER4 ticks (24 MHz) in one output sample period


def cyc(v, of_sample=False):
    """ticks per 64 samples -> CPU cycles per sample at 360 MHz (and % of a sample period)"""
    t = v / 64
    return f"{t * 15:.0f} cyc ({t / SAMPLE_TICKS * 100:.1f}%)"


def show(blob):
    h, recs = records(blob)
    print(f"log: {len(recs)} records (main {min(h['w0'], N0)} of {h['w0']} written, irq {min(h['w1'], N1)} of {h['w1']});"
          f"  since boot: voices shed {h['shed']}, voices given up {h['kills']}, audio late {h['late']},"
          f" longest half {h['max_us']} us;  saved {h['saves']}x")
    if not recs:
        return
    t0 = recs[0][0]
    cnt = {}
    for ms, _, ring, ty, a, b, c, d in recs:
        cnt[ty] = cnt.get(ty, 0) + 1
        print(f"{(ms - t0) / 1000:8.3f}  {'i' if ring == 'irq' else ' '}  {describe(ty, a, b, c, d)}")
    print(f"\n(times from the first record; 'i' = written in an interrupt; the last record was {-recs[-1][0] / 1000:.1f} s"
          f" before the log was read/saved)")
    sheds, steals, held = cnt.get(6, 0), cnt.get(7, 0), sum(1 for r in recs if r[3] == 10 and r[7])
    print(f"sheds {sheds}, steals {steals}, voices that ended while held {held}, late {cnt.get(12, 0)}")
    prof = [r for r in recs if 17 <= r[3] <= 23]
    if prof:
        def mean(ty, half):
            v = [(r[4] | r[5] << 8) if half == 0 else (r[6] | r[7] << 8) for r in recs if r[3] == ty]
            v = [x for x in v if x]
            return sum(v) / len(v) / 64 * 15 if v else 0
        doc, flt, ctl, rest, glue = mean(17, 0), mean(17, 1), mean(18, 0), mean(18, 1), mean(19, 0)
        tot = doc + flt + ctl + rest + glue
        cal = mean(23, 0)
        print(f"\nSQ-80 voice, mean over {len([r for r in recs if r[3] == 17])} s (CPU cycles per voice-sample at 360 MHz;"
              f" a sample is {SAMPLE_TICKS * 15:.0f}):")
        for name, v in (("oscillators (DOC + resampler)", doc), ("filter", flt), ("control updates (env, LFO)", ctl),
                        ("amp, fades, muffle, sum", rest), ("glue (eng_sq80.c)", glue)):
            print(f"  {name:32s} {v:6.0f}  {v / tot * 100 if tot else 0:4.0f}%")
        print(f"  {'total':32s} {tot:6.0f}  = {tot / (SAMPLE_TICKS * 15) * 100:.1f}% of the CPU per voice"
              f"\n  (includes the stage timers' own cost: 4 timer reads a voice-sample, ~{cal:.0f} cycles each)")


def main():
    args = sys.argv[1:]
    if args[:1] == ['-f']:
        show(open(args[1], 'rb').read())
        return
    cmd = args[0] if args else 'flash'
    src = {'flash': 0, 'ram': 1, 'clear': 2, 'save': 3}.get(cmd)
    if src is None:
        sys.exit(__doc__ or "usage: fm1_dlog.py [flash|ram|clear|save] | -f FILE")
    f = ask(src)
    if src >= 2:
        print(("emptied" if src == 2 else "copied to flash") if any(d[5] == 0x7F for d in f) else
              "no answer (an FM-1 without the debug log: older than FM-1_1026)")
        return
    if not f:
        sys.exit("no answer in 6 s (an FM-1 without the debug log: older than FM-1_1026)")
    blob = unpack(f)
    path = f"/tmp/fm1_dlog_{cmd}.bin"
    open(path, 'wb').write(blob)
    show(blob)
    print(f"(dump: {path})")


if __name__ == '__main__':
    main()
