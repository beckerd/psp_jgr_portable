#!/usr/bin/env python3
"""Review locally bracketed live PSP rendering trials; never infer additive wins."""
import argparse
import json
import math
from pathlib import Path
from statistics import mean, stdev


def fields(line):
    return dict(token.split('=', 1) for token in line.split()[1:] if '=' in token)


def analyze(text):
    lines = text.splitlines()
    if not lines or not lines[0].startswith('JGR_SAVINGS version=1 '):
        raise ValueError('Not a version 1 savings capture')
    header = fields(lines[0])
    records = {}
    for line in lines[1:]:
        records.setdefault(line.split()[0], []).append(fields(line))
    method, layout, end = (records[k][0] for k in ('METHOD', 'LAYOUT', 'END'))
    if header['stage'] != '2' or end['complete'] != '1' or end['error'] != '0':
        raise ValueError('Capture incomplete or interrupted; inspect raw partial rows')
    modes = {int(r['id']): r for r in records['MODE']}
    n = len(modes)-1
    if set(modes) != set(range(n+1)) or int(method['blocks']) != 4*n+1:
        raise ValueError('Invalid mode table')
    blocks = records.get('BLOCK', [])
    if len(blocks) != 4*n+1 or int(end['completed_blocks']) != len(blocks):
        raise ValueError('Missing blocks')
    samples = int(method['samples'])
    keys = {'cpu_us': 'cpu', 'player_us': 'player', 'player_detail_us': 'player_detail',
            'render_us': 'render', 'props_us': 'props', 'city_work': 'city_work'}
    # This version records these established FPS enum layouts. Refuse to
    # attribute columns after a future source change without updating here.
    if int(layout['cpu']) != 22 or int(layout['player']) != 8 or int(layout['props']) != 9:
        raise ValueError('Unsupported phase layout')
    for i, b in enumerate(blocks):
        expected = 0 if i % 2 == 0 else i//2+1 if i//2 < n else 2*n-i//2
        if int(b['index']) != i or int(b['mode']) != expected or int(b['frames']) != samples:
            raise ValueError('Incorrect order or unbalanced samples')
        if not 0 <= float(b['eye_drift2']) <= 16 or not 0 <= float(b['clip_drift']) <= .02:
            raise ValueError('Camera changed')
        for key, dimension in keys.items():
            b[key] = [int(v) for v in b[key].split(',')]
            if len(b[key]) != int(layout[dimension]) or any(v < 0 for v in b[key]):
                raise ValueError('Invalid phase vector')
        for key in ('cpu_samples_us', 'elapsed_samples_us'):
            b[key] = [int(v) for v in b[key].split(',')]
            if len(b[key]) != samples or any(v <= 0 for v in b[key]):
                raise ValueError('Missing per-frame samples')
        if sum(b['cpu_samples_us']) != sum(b['cpu_us']) or sum(b['elapsed_samples_us']) != int(b['elapsed_us']):
            raise ValueError('Sample totals disagree')
        if sum(b['player_us']) > b['cpu_us'][1]+samples or sum(b['props_us']) > b['cpu_us'][10]+samples:
            raise ValueError('Nested phases exceed parent')
        cpu = sum(b['cpu_us'])/(1000*samples)
        b['metrics'] = {
            'cpu_ms': cpu, 'fps': samples*1e6/int(b['elapsed_us']),
            'elapsed_ms': int(b['elapsed_us'])/(1000*samples),
            'ge_wait_ms': int(b['ge_us'])/(1000*samples),
            'vblank_ms': int(b['vblank_us'])/(1000*samples),
            'ticks_per_frame': int(b['ticks'])/samples,
            'player_ms': b['cpu_us'][1]/(1000*samples),
            'player_ms_per_tick': b['cpu_us'][1]/(1000*max(1, int(b['ticks']))),
            'city_ms': (b['cpu_us'][9]+b['cpu_us'][15])/(1000*samples),
            'props_ms': b['cpu_us'][10]/(1000*samples),
            'actors_and_ped_ms': sum(b['cpu_us'][j] for j in (11,16,17,18,19,20,21))/(1000*samples),
            'effects_ms': b['cpu_us'][12]/(1000*samples),
            'wall_graffiti_ms': b['cpu_us'][14]/(1000*samples),
            'city_triangles': int(b['city_triangles'])/samples,
            'pedestrians': int(b['peds'])/samples,
            'observer_ms': int(b['observer_us'])/(1000*samples),
            'fallbacks': int(b['fallbacks']),
        }
    normal = [b['metrics'] for b in blocks[::2]]
    baseline = {k: mean(b[k] for b in normal) for k in normal[0]}
    baseline['fps'] = 1000/baseline['elapsed_ms']
    rows = []
    for mode in range(1, n+1):
        trials = []
        for i in (2*mode-1, 4*n-2*mode+1):
            a, b, c = blocks[i-1:i+2]
            reference = {k: .5*(a['metrics'][k]+c['metrics'][k]) for k in baseline}
            reference['fps'] = 1000/reference['elapsed_ms']
            delta = {k: reference[k]-b['metrics'][k] for k in baseline}
            drift = abs(a['metrics']['cpu_ms']-c['metrics']['cpu_ms'])
            # Descriptive noise indicator only: frames are correlated, so
            # this is deliberately not labeled a statistical confidence CI.
            spread = max(stdev(r['cpu_samples_us'])/1000 for r in (a,b,c))
            trials.append({'block': i, 'baseline': reference, 'test': b['metrics'],
                           'saved': delta, 'baseline_drift_ms': drift,
                           'frame_spread_ms': spread})
        savings = [t['saved']['cpu_ms'] for t in trials]
        noise = max(.25, *(t['baseline_drift_ms'] for t in trials),
                    *(t['frame_spread_ms']/math.sqrt(samples) for t in trials))
        stable = min(savings) > noise and abs(savings[0]-savings[1]) <= max(1., .5*abs(mean(savings)))
        if any(t['test']['fallbacks'] or t['baseline']['fallbacks'] for t in trials):
            stable = False
        rows.append({'mode': mode, 'name': modes[mode]['name'], 'kind': modes[mode]['kind'],
                     'cpu_saved_ms': mean(savings), 'repeat_range_ms': [min(savings), max(savings)],
                     'noise_indicator_ms': noise,
                     'repeatable_signal': stable, 'trials': trials})
    rows.sort(key=lambda r: (r['kind'] != 'candidate', -r['cpu_saved_ms']))
    return {'build': header['build'], 'baseline': baseline,
            'cpu_reduction_to_33_33ms': max(0., baseline['cpu_ms']-1000/30),
            'limits': 'CPU wall-time target is a screening threshold, not a guarantee of 30 FPS. '
                      'Live actors evolve; inspect neighboring baselines and both repeats. '
                      'Removal tests bound only the omitted visual work; simulation remains. '
                      'Do not add savings from separate modes. Stationary-view gains need a moving playtest.',
            'results': rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--json', type=Path)
    args = parser.parse_args()
    result = analyze(args.capture.read_text())
    if args.json:
        args.json.write_text(json.dumps(result, indent=2)+'\n')
    b = result['baseline']
    print(f"Baseline: {b['fps']:.2f} FPS, {b['cpu_ms']:.2f} ms CPU, {b['ge_wait_ms']:.2f} ms GE wait; "
          f"{b['ticks_per_frame']:.2f} ticks/frame")
    print(f"CPU reduction to 33.33 ms: {result['cpu_reduction_to_33_33ms']:.2f} ms (not an FPS promise)")
    print('Kind       Test                            CPU saved   Repeat range    Signal')
    for r in result['results']:
        low, high = r['repeat_range_ms']
        print(f"{r['kind']:10} {r['name']:31} {r['cpu_saved_ms']:7.2f} ms {low:6.2f}..{high:6.2f}  "
              f"{'repeatable' if r['repeatable_signal'] else 'uncertain/no saving'}")
    print(result['limits'])


if __name__ == '__main__':
    main()
