#!/usr/bin/env python3
"""Moving-traffic render bypass: workload proof and matched frame deadlines."""
import argparse
import json
from pathlib import Path
from analyze_render_isolation import analyze
from analyze_frame_deadlines import report as deadlines, summarize


def report(path):
    analysis = analyze(path)
    if not analysis['traffic_test']:
        raise ValueError('Expected a traffic render capture')
    samples = deadlines([path])['captures'][0]['samples']
    windows = {w['index']: summarize([s for s in samples if s['window'] == w['index']])
               for w in analysis['windows']}
    proof = {w['index']: w['traffic'] for w in analysis['windows']}
    health = analysis['health']
    unhealthy = (health.get('me') != '1' or health.get('audio') != '1' or
                 any(int(health.get(k, 0)) for k in ('stops', 'audio_timeouts', 'audio_fallbacks', 'quarantined')))
    comparisons = []
    for c in analysis['comparisons']:
        before, after = [windows[i] for i in c['baseline_windows']]
        target = windows[c['window']]
        shared = target['mean_ms'].keys() & before['mean_ms'].keys() & after['mean_ms'].keys()
        warnings = list(c['warnings'])
        if unhealthy:warnings.append('ME/audio health is not clean; inspect counters before attributing savings')
        comparisons.append({'round': c['round'], 'baseline_before': before, 'traffic_render_off': target,
            'baseline_after': after,
            'traffic_work': {'before': proof[c['baseline_windows'][0]], 'off': proof[c['window']], 'after': proof[c['baseline_windows'][1]]},
            'saved_ms': {k: (before['mean_ms'][k]+after['mean_ms'][k])/2-target['mean_ms'][k] for k in sorted(shared)},
            'warnings': warnings})
    return {'analysis': analysis, 'comparisons': comparisons,
            'interpretation': ['Full moving-vehicle rendering is removed; simulation, collision and parked vehicles remain.',
                'Compare both repeats and the adjacent baseline vehicle counts; traffic remains live.',
                'FPS is measured. CPU-ready and observed GPU-finish times show savings hidden by VBlank pacing.',
                'Savings include preparation, submissions and contention; removing depth writes can change later overdraw.']}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    result = json.dumps(report(args.capture), indent=2)+'\n'
    if args.out:args.out.write_text(result)
    else:print(result, end='')


if __name__ == '__main__':main()
