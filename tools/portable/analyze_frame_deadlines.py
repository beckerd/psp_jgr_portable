#!/usr/bin/env python3
"""Reconstruct presentation deadlines from existing PSP isolation captures.

The following frame's logic overlaps the displayed frame's GPU work. A
small final sceGuSync wait therefore cannot establish that the GPU is fast.
All positions here share the preceding swap timestamp as their origin.
"""
import argparse
import json
from pathlib import Path
from statistics import mean, median

from analyze_render_isolation import analyze, elapsed, signed_delta


# Nominal two-blank PSP presentation interval, not a measured VBlank phase.
DEADLINE_US = 33367
MARGIN_US = 1000


def timeline(sample):
    s = {k: int(v) for k, v in sample.items()}
    present, blank, wait = (s[k] for k in ('present_us', 'vblank_us', 'ge_wait_us'))
    if min(present, blank, wait) < 0 or present < blank + wait:
        raise ValueError('Impossible presentation/wait durations')
    # end = fence_begin + ge_wait + vblank; previous_end = end - present.
    fence = present - blank - wait
    result = {'frame': s['frame'], 'ticks': s['ticks'], 'overlap_ticks': s['overlap_ticks'],
              'present_us': present, 'cpu_fence_us': fence, 'ready_us': present - blank,
              'overlap_logic_us': s['overlap_logic_us'], 'ge_wait_us': wait,
              'vblank_us': blank}
    if s['gpu_valid']:
        if any(elapsed(s['gpu_finish_us'], s[k]) > 10000000
               for k in ('gpu_begin_us', 'gpu_tail_us')):
            raise ValueError('Invalid GPU timestamp order/range')
        for name, field in [('list_begin', 'gpu_begin_us'), ('list_tail', 'gpu_tail_us'),
                            ('finish_observed', 'gpu_finish_us')]:
            result[name + '_us'] = fence + signed_delta(s[field], s['fence_begin_us'])
        if not 0 <= result['list_begin_us'] <= result['list_tail_us'] <= result['finish_observed_us']:
            raise ValueError('GPU observation outside the presented frame')
        # The callback is read after the fence/swap. It cannot be in the future.
        if result['finish_observed_us'] > present:
            raise ValueError('GPU observation after presentation')
        result['tail_to_finish_us'] = elapsed(s['gpu_finish_us'], s['gpu_tail_us'])
    return result


def summarize(samples):
    gpu = [s for s in samples if 'finish_observed_us' in s]
    fields = ('present', 'cpu_fence', 'ready', 'overlap_logic', 'ge_wait', 'vblank')
    result = {'frames': len(samples), 'gpu_observations': len(gpu),
              'fps': 1e6 / mean(s['present_us'] for s in samples),
              'mean_ms': {k: mean(s[k + '_us'] for s in samples) / 1000 for k in fields},
              'ticks_per_frame': mean(s['ticks'] for s in samples),
              'overlap_ticks_per_frame': mean(s['overlap_ticks'] for s in samples),
              'cpu_fence_after_nominal_deadline': sum(s['cpu_fence_us'] > DEADLINE_US for s in samples),
              'ready_after_nominal_deadline': sum(s['ready_us'] > DEADLINE_US for s in samples)}
    if gpu:
        for k in ('list_begin', 'list_tail', 'finish_observed', 'tail_to_finish'):
            values = sorted(s[k + '_us'] / 1000 for s in gpu)
            result['mean_ms'][k] = mean(values)
            result.setdefault('distribution_ms', {})[k] = {
                'min': values[0], 'median': median(values),
                'p95': values[(95 * len(values) + 99) // 100 - 1], 'max': values[-1]}
        for margin in (0, MARGIN_US):
            deadline = DEADLINE_US + margin
            result['late_observations_' + str(margin) + 'us_margin'] = {
                'gpu_finish': sum(s['finish_observed_us'] > deadline for s in gpu),
                'both_cpu_and_gpu': sum(min(s['cpu_fence_us'], s['finish_observed_us']) > deadline for s in gpu),
                'gpu_only': sum(s['cpu_fence_us'] <= deadline < s['finish_observed_us'] for s in gpu),
                'cpu_only': sum(s['finish_observed_us'] <= deadline < s['cpu_fence_us'] for s in gpu)}
    return result


def capture(path):
    checked = analyze(path)  # Validate identity, schedule, counts and timestamp spans.
    windows = {w['index']: w for w in checked['windows']}
    groups, samples = {}, []
    for line in Path(path).read_text().splitlines():
        if not line.startswith('SAMPLE '):
            continue
        raw = dict(word.split('=', 1) for word in line.split()[1:])
        w = windows[int(raw['window'])]
        s = timeline(raw)
        s.update(window=w['index'], mask=w['mask'])
        groups.setdefault(w['mask'], []).append(s)
        samples.append(s)
    modes = []
    for mask, frames in groups.items():
        mode = {'mask': mask, 'name': next(w['name'] for w in windows.values() if w['mask'] == mask),
                **summarize(frames)}
        mode['by_overlap_ticks'] = {str(n): summarize([f for f in frames if f['overlap_ticks'] == n])
                                    for n in sorted({f['overlap_ticks'] for f in frames})}
        modes.append(mode)
    normal = [w for w in windows.values() if not w['mask']]
    return {'path': str(path), 'build': checked['build'], 'complete': checked['complete'],
            'health': checked['health'], 'hypothesis_timing': checked['hypothesis_timing'],
            'baseline_views': [{'player': w['player'], 'eye': w['eye'], 'forward': w['forward'],
                                'player_drift': w['player_drift'], 'eye_drift': w['eye_drift'],
                                'angle_drift': w['angle_drift']} for w in normal],
            'modes': modes, 'samples': samples,
            'matched_interventions': checked['comparisons']}


def report(paths):
    captures = [capture(p) for p in paths]
    return {'nominal_two_vblank_deadline_us': DEADLINE_US,
            'conservative_lateness_margin_us': MARGIN_US,
            'same_build': len({c['build'] for c in captures}) == 1,
            'captures': captures,
            'limitations': [
                'GPU finish is callback-observed completion, including dispatch latency, not a hardware busy counter.',
                'List lifetime includes stalls while the CPU feeds commands. Tail-to-finish starts after the final commands were appended.',
                'CPU fence time includes the following frame\'s logic; current-frame logic must not be added to this timeline.',
                'The deadline is nominal. Captures lack VBlank edge timestamps; the separate 1 ms margin is a sensitivity check, not callback calibration.',
                'These windows show sustained conditions, not necessarily the first missed deadline on entering the area.',
                'Pixel suppression preserves CPU/GE geometry work but changes depth writes and later overdraw. Savings across masks are not additive.',
                'Faster per-tick CPU wall time with pixel suppression is consistent with contention; it does not separately measure bus stalls or preemption.',
                'Cross-view comparisons have different visible workloads and live actor states. Use within-view interventions for causal claims.'
            ]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', type=Path, nargs='+')
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    result = json.dumps(report(args.captures), indent=2) + '\n'
    if args.out:
        args.out.write_text(result)
    else:
        print(result, end='')


if __name__ == '__main__':
    main()
