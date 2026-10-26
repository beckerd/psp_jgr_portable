#!/usr/bin/env python3
"""One report for the comprehensive GPU sweep, including aligned deadlines."""
import argparse
import json
from pathlib import Path

from analyze_render_isolation import analyze
from analyze_frame_deadlines import report as deadline_report, summarize


def report(path):
    analysis = analyze(path)
    if not analysis['gpu_focus']:
        raise ValueError('Expected a comprehensive GPU focus capture')
    deadlines = deadline_report([path])
    samples = deadlines['captures'][0]['samples']
    windows = {w['index']: summarize([s for s in samples if s['window'] == w['index']])
               for w in analysis['windows']}
    aligned = []
    for c in analysis['comparisons']:
        before, after = [windows[i] for i in c['baseline_windows']]
        target = windows[c['window']]
        shared = target['mean_ms'].keys() & before['mean_ms'].keys() & after['mean_ms'].keys()
        aligned.append({'window': c['window'], 'name': c['name'], 'round': c['round'],
                        'saved_ms': {k: (before['mean_ms'][k] + after['mean_ms'][k]) / 2 - target['mean_ms'][k]
                                     for k in sorted(shared)},
                        'baseline_before': before, 'target': target, 'baseline_after': after})
    results = []
    for name in dict.fromkeys(c['name'] for c in analysis['comparisons']):
        rounds = [c for c in analysis['comparisons'] if c['name'] == name]
        warnings = list(dict.fromkeys(w for c in rounds for w in c['warnings']))
        effects = [c['saved_ms'].get('gpu_list_lifetime') for c in rounds]
        observed = [c['saved_ms'].get('finish_observed') for c in aligned if c['name'] == name]
        results.append({
            'name': name, 'rounds': len(rounds),
            'gpu_list_reduction_ms': effects,
            'gpu_finish_after_previous_swap_reduction_ms': observed,
            'before_vblank_reduction_ms': [c['saved_ms']['before_vblank'] for c in rounds],
            'cpu_submission_reduction_ms': [c['saved_ms']['submit'] for c in rounds],
            'baseline_drift_ms': [c['baseline_change_ms'] for c in rounds],
            'positive_in_both_rounds': len(effects) == 2 and all(v is not None and v > 0 for v in effects),
            'warnings': warnings,
        })
    return {'analysis': analysis, 'deadlines': deadlines, 'matched_deadlines': aligned, 'repeated_results': results,
            'interpretation': [
                'NORMAL_WITHOUT_ADAPTER measures the opaque material adapter overhead; it is not a graphics optimization and is not an exact correction for other modes.',
                'CITY_OPAQUE_TEXTURE_OFF retains geometry, depth and alpha/water paths. A reduction implicates opaque texture sampling/traffic, without separating residency, cache/filtering or other texture costs.',
                'Other masks suppress pixels using 1x1 scissor; geometry and draw-time animation still run. Depth and later overdraw can change.',
                'Positive in both rounds is descriptive, not statistical significance. Inspect baseline drift, per-frame deadline distributions, work-count changes and absent passes.',
                'Do not add intervention savings. Empty effect passes are explicitly unexercised, not exonerated.',
            ]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    result = json.dumps(report(args.capture), indent=2) + '\n'
    if args.out:
        args.out.write_text(result)
    else:
        print(result, end='')


if __name__ == '__main__':
    main()
