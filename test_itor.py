"""Independent SMF and RCP readers for the subset used by these fixtures."""
from pathlib import Path
from tempfile import TemporaryDirectory
import struct
import subprocess
import sys


def vlq(src):
    v = 0
    for b in src:
        v = v*128 + (b & 127)
        if b < 128:
            return v
    raise AssertionError("short VLQ")


def midi(data, ppq):
    _, tracks, div = struct.unpack_from(">HHH", data, 8)
    pos = 14
    events = []
    for _ in range(tracks):
        assert data[pos:pos+4] == b'MTrk'
        length = int.from_bytes(data[pos+4:pos+8], "big")
        pos += 8
        src = iter(data[pos:pos+length])
        pos += length
        tick = 0
        while True:
            tick += vlq(src)
            b = next(src)
            if b >= 128:
                status = b
            if status >= 240:
                kind = next(src) if status == 255 else status
                payload = bytes(next(src) for _ in range(vlq(src)))
                if kind == 47:
                    break
            else:
                kind = status >> 4
                payload = (next(src) if b >= 128 else b,
                           0 if kind in (12, 13) else next(src))
            events.append((tick, status & 15, kind, payload))
    notes, controls, sysex = [], [], []
    active = {}
    tempos = [(0, 120)]
    meter = (4, 4)
    for tick, ch, kind, p in sorted(events, key=lambda e: e[0]):
        t = (tick*ppq + div//2)//div
        if kind == 81:
            bpm = 60000000/int.from_bytes(p, "big")
            if tick:
                tempos.append((t, bpm))
            else:
                tempos[0] = (0, bpm)
        elif kind == 88 and tick == 0:
            meter = (p[0], 1 << p[1])
        elif kind == 240:
            sysex.append((t, p))
        elif kind == 9 and p[1]:
            assert (ch, p[0]) not in active
            active[ch, p[0]] = (t, p[1])
        elif kind in (8, 9):
            start, vel = active.pop((ch, p[0]))
            notes.append((ch, start, p[0], vel, max(1, t-start)))
        elif 10 <= kind <= 14:
            controls.append((ch, t, kind, *p))
    assert not active
    return sorted(notes), sorted(controls), sysex, tempos, meter


def check(path, out, *options):
    subprocess.run(["./itor", *options, path, out], check=True)
    r = out.read_bytes()
    assert r[:28] == b'RCM-PC98V2.0(C)COME ON MUSIC' and r[486] == 18
    ppq = r[448] + 256*r[487]
    expected = midi(path.read_bytes(), ppq)
    assert tuple(r[450:452]) == expected[4]
    notes, controls, sysex = [], [], []
    tempos = [(0, r[449])]
    pos = 1414
    for i in range(18):
        size = int.from_bytes(r[pos:pos+2], "little")
        assert size >= 48 and size % 4 == 0
        end = pos + size
        ch = r[pos+4]
        assert ch in (i, 255)
        pos += 44
        t = 0
        while pos < end:
            op, step, a, b = r[pos:pos+4]
            pos += 4
            if op == 254:
                assert pos == end
                break
            assert ch < 16
            if op < 128:
                if a:
                    notes.append((ch, t, op, b, a))
            elif op == 231:
                assert b == 0
                tempos.append((t, a*r[449]/64))
            elif op == 152:
                buf = bytearray()
                while r[pos] == 247:
                    assert r[pos+1] == 0
                    buf.extend(r[pos+2:pos+4])
                    pos += 4
                sysex.append((t, bytes(buf[:buf.index(247)+1])))
            elif op != 253:
                kind = {237:10, 235:11, 236:12, 234:13, 238:14}[op]
                controls.append((ch, t, kind, a, b))
            t += step
        else:
            raise AssertionError("missing FE")
    assert pos == len(r)
    bar = ppq * 4 * expected[4][0] // expected[4][1]
    segments = []
    for ch, start, key, vel, gate in expected[0]:
        while gate > 255:
            span = min(240, bar - start % bar) if bar else 240
            segments.append((ch, start, key, vel, span + 1))
            start += span
            gate -= span
        segments.append((ch, start, key, vel, gate))
    assert sorted(notes) == sorted(segments)
    assert sorted(controls) == expected[1]
    assert sysex == expected[2]
    assert len(tempos) == len(expected[3])
    for j, ((at, bpm), (tick, original)) in enumerate(zip(tempos, expected[3])):
        assert at == tick and abs(bpm-original) <= (r[449]/128 if j else .5)
    print(path.name, len(r), "bytes", len(notes), "notes",
          sum(c[2] == 12 for c in controls), "PC", tempos, "tempo", len(sysex), "SysEx")
    return ppq


with TemporaryDirectory() as tmp:
    out = Path(tmp)/'out.rcp'
    mid = Path(tmp)/'test.mid'
    # Two tracks, running status, simultaneous keys, 10-quarter gate and long rest.
    tracks = ['00 ff5804 03021808 00 ff5103 07a120 00 ff2f00',
              '00 f003 7e01f7 00 bf0001 00 2002 00 cf05 00 ef007f '
              '00 df33 00 af4020 00 9f4040 00 4341 60 4300 8660 4000 '
              '9000 cf07 00 ff2f00']
    mid.write_bytes(b'MThd'+struct.pack('>IHHH', 6, 1, 2, 96) + b''.join(
        b'MTrk'+struct.pack('>I', len(x))+x for x in map(bytes.fromhex, tracks)))
    assert check(mid, out) == 48
    for arg in sys.argv[1:]:
        check(Path(arg), out)

    def invoke(*args, ok=True):
        result = subprocess.run(["./itor", *args], capture_output=True)
        assert (result.returncode == 0) == ok, (args, result.stderr)
        return result

    for args in [("-bn", mid), ("-NP", mid), ("-CK", mid), ("-R",)]:
        result = invoke(*args, ok=False)
        assert result.returncode == 21 and b"RCD" in result.stderr
    for args in [("-R", mid), ("-T47", mid), ("-T481", mid), ("-P", mid, out)]:
        result = invoke(*args, ok=False)
        assert result.returncode == 20 and b"Usage" in result.stderr
    assert check(mid, out, "-T96") == 96

    # Four bars with a second sustained note and SysEx across a split.
    data = bytes.fromhex("00 904656 60 f003 7e01f7 8170 90475a "
                         "8250 b00120 60 804600 8140 4700 00 ff2f00")
    mid.write_bytes(b'MThd'+struct.pack('>IHHH', 6, 0, 1, 48) +
                    b'MTrk'+struct.pack('>I', len(data))+data)
    assert check(mid, out) == 48

    # Unmatched note-off triggers a warning without lowering the PPQ.
    events = bytes.fromhex("00 803c00 00 903c40 78 803c00 00 ff2f00")
    fixture = (b'MThd'+struct.pack('>IHHH', 6, 0, 1, 480) +
               b'MTrk'+struct.pack('>I', len(events))+events)
    base = Path(tmp)/'song'
    target = base.with_suffix('.RCP')
    for ext in ['.STD', '.mff', '.MID']:
        source = base.with_suffix(ext)
        source.write_bytes(fixture)
        result = invoke("-bPc", base)
        assert b"Warning" in result.stderr and b"48 PPQ" in result.stdout
        assert target.read_bytes()[448] == 48
        target.unlink()
        source.unlink()
    source.write_bytes(fixture)
    for opt, ppq in [("-T96", 96), ("-T", 240), ("-t480", 480), ("-T480T72", 72)]:
        result = invoke("-n", opt, base)
        assert not result.stdout and not result.stderr
        r = target.read_bytes()
        assert r[448]+256*r[487] == ppq and r[1414+44+2] == ppq//4
        target.unlink()
    invoke(base, source, ok=False)
    assert source.read_bytes() == fixture
