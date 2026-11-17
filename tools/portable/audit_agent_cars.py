#!/usr/bin/env python3
"""Compare original mission chains and parked-car placements with PSP assets.

Reads every authored subgroup up to its original terminator, including groups
longer than the legacy converter's eight-subgroup cap. Reports all parked
families; black agent/Benz entries are type 29 with nonzero pose. Counts are
mission-bank records, not simultaneous live actors. No original payload is
included in this tool. Detailed output belongs beside private asset proofs.
"""
from pathlib import Path
import argparse
import struct
import json
import collections
import math
from disc import Disc

def audit(gdi, assets):
    with Disc(Path(gdi)) as D:
        A = Path(assets)
        u = lambda b, a: struct.unpack_from('<I', b, a)[0]

        def archive(name):
            e = D.entry('JETRADIO/' + name + '.AFS')

            def read(o, n):
                skip = o % 2048
                return D.extent(e.lba + o // 2048, skip + n)[skip:]
            count = u(read(0, 8), 4)
            tab = read(0, 8 + count * 8 + 8)
            names = None
            for at in (8 + count * 8, 524280):
                if at + 8 > e.size:
                    continue
                (off, size) = struct.unpack('<II', read(at, 8))
                if off and off + size <= e.size and (size >= count * 48):
                    names = read(off, count * 48)
                    break
            assert names is not None
            return [(names[i * 48:i * 48 + 32].split(b'\x00')[0].decode(), read(*struct.unpack_from('<II', tab, 8 + i * 8))) for i in range(count)]

        def chain(b, magic, base, link):
            a = 0
            seen = set()
            while True:
                assert a not in seen and b[a:a + 4] == magic
                seen.add(a)
                yield a
                p = u(b, a + link)
                if not p:
                    break
                a = p - base
        sets = archive('MISSIONSET')
        ms = archive('E_MISSIONDATA')
        us = archive('MISSIONDATA')
        missions = []
        for (i, (name, b)) in enumerate(ms):
            if b[:4] != b'JMDc':
                continue
            n = name.split('_')[-1].split('.')[0].upper()
            if n in {'S1M07', 'S2M03', 'S2M07', 'S3M07', 'S6M01'}:
                assert us[i][0] == name
                b = us[i][1]
            for (j, a) in enumerate(chain(b, b'JMDc', 2363359232, 236)):
                (stage, mid, bank, kind) = struct.unpack_from('<4I', b, a + 8)
                missions.append(dict(name=n, record=j, stage=stage, mission=mid, bank=bank, kind=kind))
        prepared_missions = (A / 'missions.bin').read_bytes()
        assert prepared_missions[:4] == b'MIS3' and u(prepared_missions, 4) == len(missions)
        for (i, m) in enumerate(missions):
            at = 8 + i * 88
            (stage, mid, bank, kind) = struct.unpack_from('<4I', prepared_missions, at)
            assert (stage, mid, bank, kind) == (m['stage'], m['mission'], m['bank'], m['kind'])
            assert prepared_missions[at + 32:at + 48].split(b'\x00')[0].decode() == m['name']
            assert i - u(prepared_missions, at + 84) == m['record']

        def original(b, header):
            w = lambda a: u(b, a - 2363383808)
            result = []
            table = u(b, header + 24)
            if not table:
                return result
            r = 0
            while w(table + r * 4):
                sub = w(table + r * 4)
                s = 0
                while w(sub) != 4294967295:
                    (t, trigger, quad, n, ent) = struct.unpack_from('<5I', b, sub - 2363383808)
                    if t in (26, 27, 29):
                        for k in range(1, n):
                            at = ent + k * 28 - 2363383808
                            pos = struct.unpack_from('<3f', b, at)
                            ang = struct.unpack_from('<3i', b, at + 12)
                            pose = u(b, at + 24)
                            if pose:
                                result.append(dict(record=r, sub=s, entry=k, type=t, pose=pose, pos=pos, angle=ang))
                    sub += 20
                    s += 1
                    assert s <= 256, (index, header, r, hex(sub), hex(w(sub)))
                r += 1
                assert r <= 64
            return result

        def port(b):
            assert b[:4] == b'GRP1'
            a = 8
            out = []
            for r in range(u(b, 4)):
                ns = u(b, a)
                a += 4
                for s in range(ns):
                    (t, n) = (u(b, a), u(b, a + 40))
                    a += 44
                    for k in range(1, n):
                        at = a + k * 28
                        pose = u(b, at + 24)
                        if t in (26, 27, 29) and pose:
                            pos = struct.unpack_from('<3f', b, at)
                            rot = struct.unpack_from('<3f', b, at + 12)
                            ang = tuple((round(x * (65536 / (2 * math.pi))) for x in rot))
                            out.append(dict(record=r, sub=s, entry=k, type=t, pose=pose, pos=pos, angle=ang))
                    a += n * 28
            assert a == len(b)
            return out
        rows = []
        allcars = []
        errors = []
        checked = []
        legacy = [i for (i, (_, b)) in enumerate(sets) if b[:4] != b'JMSc']
        assert not any((m['bank'] in legacy for m in missions)), 'Playable mission references an unexamined legacy set'
        for (index, (name, b)) in enumerate(sets):
            if b[:4] != b'JMSc':
                continue
            checked.append(index)
            subrows = []
            prepared = port((A / f'set{index}_groups.bin').read_bytes()) if (A / f'set{index}_groups.bin').exists() else None
            for (subset, h) in enumerate(chain(b, b'JMSc', 2363383808, 80)):
                src = original(b, h)
                subrows.append(src)
                if src != prepared:
                    errors.append((index, subset, 'missing' if prepared is None else 'mismatch'))
            if not any(subrows):
                continue
            used = [m for m in missions if m['bank'] == index]
            counts = collections.Counter(((x['type'], x['pose']) for x in subrows[0]))
            row = dict(bank=index, subsets=len(subrows), counts={str(k): v for (k, v) in counts.items()}, missions=used, cars=subrows[0])
            rows.append(row)
            allcars += subrows[0]
        report = dict(release=D.identify(), mission_files=len(ms), mission_records=len(missions), mission_set_files=len(sets), checked_banks=checked, unused_legacy_banks=legacy, banks_with_parked_vehicles=rows, errors=errors, mission_set_variants=sum((len(list(chain(b, b'JMSc', 2363383808, 80))) for (_, b) in sets if b[:4] == b'JMSc')))
        return report

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--gdi', type=Path, required=True)
    p.add_argument('--assets', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    a = p.parse_args()
    report = audit(a.gdi, a.assets)
    a.out.write_text(json.dumps(report, indent=2) + '\n')
    for row in report['banks_with_parked_vehicles']:
        cars = sum((c['type'] == 29 for c in row['cars']))
        if cars:
            print('bank', row['bank'], 'agent cars', cars, 'missions', ','.join((m['name'] for m in row['missions'])))
    print('Audited', report['mission_records'], 'mission records,', report['mission_set_files'], 'banks,', report['mission_set_variants'], 'linked variants; mismatches:', len(report['errors']))
    if report['errors']:
        raise SystemExit(1)
if __name__ == '__main__':
    main()
