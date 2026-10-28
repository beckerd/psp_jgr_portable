#!/usr/bin/env python3
"""Read the short PSP geometry experiment; refuse unmatched causal pairs.

Counter layout: https://github.com/pspdev/pspsdk/blob/master/src/debug/pspdebug.h
Physical PSP controls confirm the SDK layout: 0x0c is internal stalls,
0x10 memory stalls, 0x24 uncached loads, 0x44 FPU instructions. The older
hardware tables insert a nonexistent total-stalls counter and shift names.
Version-1 capture labels inherited that error; raw register values survive.
The extra word at 0x50 is retained in old files but is not interpreted.
Memory stalls include intrinsic latency. Only the matched GE intervention
estimates contention; its observer effect and scheduling limits remain.
"""
import argparse
import collections
import json
import statistics
from pathlib import Path


def fields(line):
    return dict(item.split('=', 1) for item in line.split()[1:] if '=' in item)


def vector(value):
    return [int(v) for v in value.split(',')]


def control_evidence(text):
    controls, build = {}, None
    for line in text.splitlines():
        f = fields(line)
        if line.startswith('JGR_GEOMETRY '):
            build = f.get('build')
        elif line.startswith('CONTROL '):
            controls[f['kind']] = f
    math, memory = controls.get('fpu_add'), controls.get('uncached_load')
    math_signature = bool(math and 4096 <= vector(math['raw'])[16] <= 4128)
    memory_signature = bool(memory and vector(memory['raw'])[8] >= 4096)
    math_clean = bool(math and math['uninterrupted'] == '1')
    memory_clean = bool(memory and memory['uninterrupted'] == '1')
    return dict(build=build, fpu_signature=math_signature,
                uncached_load_signature=memory_signature,
                fpu_uninterrupted=math_clean, memory_uninterrupted=memory_clean,
                layout_supported=math_signature and math_clean and memory_signature,
                both_controls_uninterrupted=math_clean and memory_clean)


def analyze(text, reference_text=None):
    frames, phases, controls, observers = {}, {}, {}, {}
    complete = False
    for line in text.splitlines():
        f = fields(line)
        if line.startswith('FRAME '):
            frames[int(f['sample'])] = f
        elif line.startswith('PHASE '):
            phases[int(f['sample']), int(f['phase'])] = f
        elif line.startswith('CONTROL '):
            controls[f['kind']] = f
        elif line.startswith('OBSERVER_SAMPLE '):
            observers[int(f['sample'])] = f
        elif line.startswith('END '):
            complete = f.get('complete') == '1'
    warnings = []
    if not complete:
        warnings.append('Incomplete capture; do not interpret.')
    evidence = control_evidence(text)
    reference = control_evidence(reference_text) if reference_text is not None else None
    signatures = evidence['layout_supported']
    used_reference = False
    if not signatures and reference and evidence['build'] and reference['build'] == evidence['build'] and reference['layout_supported']:
        signatures = used_reference = True
    if not evidence['both_controls_uninterrupted']:
        warnings.append('A control workload was preempted; do not use its duration as an arithmetic/memory benchmark.')
    if not signatures:
        warnings.append('No clean FPU signature plus supporting uncached-load signature; counter layout is unverified for this capture.')
    groups = collections.defaultdict(lambda: {0: [], 1: []})
    baseline_groups = collections.defaultdict(lambda: {0: [], 1: []})
    results = []
    for sample, f in sorted(frames.items()):
        p = phases.get((sample, 6))  # CITY_GEOMETRY
        if p is None:
            warnings.append(f'Sample {sample}: geometry row missing.')
            continue
        raw, clean = vector(p['raw']), vector(p['clean'])
        mhz = int(f['cpu_mhz'])
        us, clean_us = int(p['us']), int(p['clean_us'])
        cpu_ratio = raw[1] / (us * mhz) if us and mhz else 0
        # Sequential MMIO reads are not an atomic snapshot. Allow small
        # skew, but do not assign cycle-derived milliseconds when the
        # nominal CPU clock doesn't explain the counter rate.
        clock_valid = .8 <= cpu_ratio <= 1.2
        observer = observers.get(sample, {})
        matching = observer.get('matched') == '1'
        baseline = vector(observer['baseline_us'])[6] if matching else None
        measured = vector(observer['instrumented_us'])[6] if matching else None
        overhead = measured - baseline if matching else None
        if matching and baseline and overhead > .25 * baseline:
            warnings.append(f'Sample {sample}: counter observer adds over 25% to geometry; '
                            'use the no-counter baseline for the contention comparison.')
        item = dict(sample=sample, deferred=int(f['deferred']), error=int(f['error']),
                    geometry_wall_ms=us / 1000, clean_coverage=clean_us / us if us else 0,
                    interrupted_segments=int(p['interrupted']), total_segments=int(p['segments']),
                    cpu_cycles=raw[1], memory_stall_cycles=raw[3],
                    internal_stall_cycles=raw[2], cop_stall_cycles=raw[4], vfpu_stall_cycles=raw[5],
                    fpu_instructions=raw[16], vfpu_instructions=raw[17],
                    instruction_cache_misses=raw[12], data_cache_misses=raw[13],
                    data_writebacks=raw[14], uncached_stores=raw[9],
                    cpu_rate_ratio=cpu_ratio, clock_valid=clock_valid,
                    observer_matched=matching,
                    observer_geometry_ms=overhead / 1000 if matching else None,
                    baseline_geometry_ms=baseline / 1000 if matching else None,
                    memory_stall_ms=raw[3] / mhz / 1000 if clock_valid and signatures else None,
                    clean_memory_fraction=clean[3] / clean[1] if clean[1] and signatures else None)
        results.append(item)
        if not complete:
            continue
        if not int(f['me']) or not int(f['audio']) or observer.get('health_ok') != '1':
            warnings.append(f'Sample {sample}: ME/audio health differs from the intended path.')
            continue
        key = tuple(f[k] for k in ('stage', 'clip_bits', 'hash', 'batches', 'tested',
                                  'classified', 'clipped', 'draws', 'cpu_mhz', 'bus_mhz',
                                  'me_stops', 'audio_timeouts', 'audio_fallbacks'))
        if matching:
            baseline_groups[key][item['deferred']].append(item)
        if item['error'] or not signatures or not clock_valid:
            continue
        groups[key][item['deferred']].append(item)
    baseline_comparisons = []
    for modes in baseline_groups.values():
        live, idle = modes[0], modes[1]
        if live and idle:
            baseline_comparisons.append(dict(
                live_samples=[r['sample'] for r in live], idle_samples=[r['sample'] for r in idle],
                live_geometry_ms=statistics.mean(r['baseline_geometry_ms'] for r in live),
                idle_geometry_ms=statistics.mean(r['baseline_geometry_ms'] for r in idle),
                live_minus_idle_ms=statistics.mean(r['baseline_geometry_ms'] for r in live)-statistics.mean(r['baseline_geometry_ms'] for r in idle)))
    comparisons = []
    for modes in groups.values():
        live, idle = modes[0], modes[1]
        if not live or not idle:
            continue
        mean = lambda rows, key: statistics.mean(r[key] for r in rows)
        both_baselines = all(r['observer_matched'] for r in live + idle)
        baseline_delta = (mean(live, 'baseline_geometry_ms') - mean(idle, 'baseline_geometry_ms')
                          if both_baselines else None)
        comparisons.append(dict(live_samples=[r['sample'] for r in live],
                                idle_samples=[r['sample'] for r in idle],
                                instrumented_live_minus_idle_ms=mean(live, 'geometry_wall_ms')-mean(idle, 'geometry_wall_ms'),
                                memory_stall_live_minus_idle_ms=mean(live, 'memory_stall_ms')-mean(idle, 'memory_stall_ms'),
                                baseline_live_minus_idle_ms=baseline_delta,
                                live_clean_coverage=mean(live, 'clean_coverage'),
                                idle_clean_coverage=mean(idle, 'clean_coverage')))
    if not comparisons:
        warnings.append('No hardware-validated identical-geometry pair; hardware attribution unavailable.')
    if not baseline_comparisons:
        warnings.append('No matching baseline live/idle pair; no contention conclusion.')
    return dict(complete=complete, counter_signatures_valid=signatures,
                counter_layout='pspsdk', control_evidence=evidence,
                reference_control_evidence=reference if used_reference else None,
                control_reference_used=used_reference,
                baseline_groups=baseline_comparisons,
                samples=results, matched_groups=comparisons, warnings=warnings,
                interpretation='Positive live-minus-idle means holding GE reduced CPU geometry cost. '
                'Compare the baseline delta as well: counters perturb caches and timing. '
                'Memory stall time is not all removable contention; non-memory time is not pure arithmetic. '
                'Interrupt handlers without a thread switch remain included; ME/audio continue in both modes.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--control-reference', type=Path,
                        help='Explicit same-device/build capture with a clean FPU control; never used for timings.')
    args = parser.parse_args()
    result = analyze(args.capture.read_text(), args.control_reference.read_text() if args.control_reference else None)
    if args.control_reference:
        import hashlib
        result['control_reference_path'] = str(args.control_reference)
        result['control_reference_sha256'] = hashlib.sha256(args.control_reference.read_bytes()).hexdigest()
    print(json.dumps(result, indent=2))
