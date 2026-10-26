#!/usr/bin/env python3
"""Rival packet removal: live FPS, matched deadlines, and ownership/work proof."""
import argparse
import json
from pathlib import Path
from analyze_render_isolation import analyze
from analyze_frame_deadlines import report as deadlines, summarize


def report(path):
    analysis = analyze(path)
    if not analysis['rival_test']:
        raise ValueError('Expected a rival capture')
    health = analysis['health']
    unhealthy = (health.get('me') != '1' or health.get('audio') != '1' or
                 any(int(health.get(k, 0)) for k in ('stops','audio_timeouts','audio_fallbacks','quarantined')))
    if unhealthy:
        for c in analysis['comparisons']:
            c['warnings'].append('ME/audio health is not clean; inspect health counters before attributing savings')
    samples = deadlines([path])['captures'][0]['samples']
    windows = {w['index']: summarize([s for s in samples if s['window'] == w['index']])
               for w in analysis['windows']}
    comparisons = []
    for c in analysis['comparisons']:
        before, after = [windows[i] for i in c['baseline_windows']]
        target = windows[c['window']]
        shared = target['mean_ms'].keys() & before['mean_ms'].keys() & after['mean_ms'].keys()
        comparisons.append({'round': c['round'], 'window': c['window'],
            'baseline_before': before, 'rivals_off': target, 'baseline_after': after,
            'saved_ms': {k: (before['mean_ms'][k]+after['mean_ms'][k])/2-target['mean_ms'][k] for k in sorted(shared)},
            'warnings': c['warnings']})
    return {'analysis': analysis, 'comparisons': comparisons,
            'interpretation': [
                'Only encounter skater bodies are targeted. AI, ME preparation, gameplay clocks, rival effects, player and native pedestrians continue.',
                'The outer CALL and publication cadence are retained; a one-word RET replaces the nested bone/material/geometry packet.',
                'Fallback frames suppress direct geometry but retain bone/material commands. They cannot establish the full ME packet cost.',
                'Check both repeats, ownership/workload changes and neighbouring baseline drift before attributing a saving.',
                'GPU finish is observed relative to the preceding swap; callback latency and CPU feed stalls are included. It is not GPU busy time.',
                'FPS is measured, not predicted from saved milliseconds. Removing rival depth writes can change subsequent overdraw.']}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    result = json.dumps(report(args.capture), indent=2)+'\n'
    if args.out:args.out.write_text(result)
    else:print(result, end='')


if __name__ == '__main__':main()
