#!/usr/bin/env python3
"""Validate and compare normal live frames with retained, fully prepared GE lists.

Prefix differences are ordered cumulative estimates, not isolated GPU counters.
The same colour image and commands must survive every full replay. Pair a slow
and fast view from the same build; no predicted gameplay FPS is derived here.
"""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
from statistics import mean, median

from analyze_frame_deadlines import timeline, summarize
from analyze_render_isolation import elapsed

SECTIONS = ['other', 'sky', 'city', 'props', 'actors', 'effects', 'hud', 'tags']
GROUPS = ['none', 'pickups', 'player_fx', 'paint_fx', 'world_tags', 'arrows', 'actor_tags']
TIMING = ('frame ticks overlap_ticks present_us logic_us submit_us overlap_logic_us ge_wait_us '
          'vblank_us gpu_begin_us gpu_tail_us gpu_finish_us gpu_valid fence_begin_us').split()
LIMITS = [
    'Live finish includes callback dispatch latency and stalls while the CPU feeds commands.',
    'Prepared times include queue/wakeup latency. Warm cache history differs from live gameplay; existing ME/audio workers may finish.',
    'Prefix timings retain earlier depth and draw order. Differences of medians estimate marginal cost; noise and cache effects can make them negative.',
    'A CALL record may contain multiple GPU primitives. Unknown materials are unannotated, not absent.',
    'Replay FPS is not gameplay FPS. No simulation or CPU command building runs during replay.',
    'The 32 preceding live frames have no replay markers; draw-observer wrapper calls remain enabled. The retained frame contains NOP checkpoints and draw annotations.'
]


def need(condition, message):
    if not condition:
        raise ValueError(message)


def stats(values):
    values = sorted(v / 1000 for v in values)
    need(bool(values), 'Missing execution timings')
    return dict(mean=mean(values), median=median(values), min=values[0],
                p95=values[(95 * len(values) + 99) // 100 - 1], max=values[-1])


def vector(row, name):
    values = [float(v) for v in row[name].split(',')]
    need(len(values) == 3 and all(math.isfinite(v) for v in values), 'Invalid camera vector')
    return values


def capture(path):
    rows = defaultdict(list)
    for line in Path(path).read_text().splitlines():
        words = line.split()
        if words:
            rows[words[0]].append(dict(word.split('=', 1) for word in words[1:] if '=' in word))
    def one(name):
        need(len(rows[name]) == 1, 'Missing/duplicate ' + name)
        return rows[name][0]
    header, end, replay = one('JGR_GPU_REPLAY'), one('END'), one('REPLAY')
    need(header['version'] == '1' and header['valid_context'] == '1', 'Invalid capture context/version')
    need(end['complete'] == end['benchmark_valid'] == '1', 'Incomplete/invalid benchmark')
    need(header['rounds'] == '2' and header['samples'] == '4', 'Unexpected replay schedule')
    need(int(replay['error']) == 0 and int(replay['mismatches']) == 0, 'Replay/image failure')
    need(replay['original_hash'] == replay['final_hash'], 'Frame was not restored')
    need(replay['commands_before'] == replay['commands_after'], 'Command list was not restored')
    points, draws, size, capacity = (int(replay[k]) for k in ('points', 'draws', 'bytes', 'capacity'))
    need(2 <= points <= 64 and 0 < draws <= 1024 and 0 < size <= capacity, 'Invalid replay bounds')
    need(int(replay['checks']) == 2 + points * 2 * 5, 'Missing full-frame image checks')
    shot = one('SCREENSHOT')
    need(int(shot['result']) == 512 * 272 * 4, 'Screenshot write failed')
    health = {k: int(v) for k, v in one('HEALTH').items()}
    need(health['me'] == health['audio'] == 1 and health['cpu_mhz'] == 333 and health['bus_mhz'] == 166,
         'ME/audio/clock configuration mismatch')
    need(all(health[k] == 0 for k in ('stops', 'audio_timeouts', 'audio_fallbacks', 'quarantined')),
         'Unhealthy ME/audio capture')
    after = one('HEALTH_AFTER')
    need(all(int(after[k]) == health[k] for k in ('me', 'audio', 'stops', 'audio_timeouts', 'audio_fallbacks', 'quarantined')),
         'ME/audio health changed during replay')
    view = one('VIEW'); live = rows['LIVE']; original = {k: int(v) for k, v in one('ORIGINAL').items()}
    need(len(live) == int(header['baseline']) == 32, 'Missing 32-frame baseline')
    need(len({r['frame'] for r in live}) == 32 and len({r['generation'] for r in live}) == 1,
         'Baseline frame/context mismatch')
    for row in live:
        need(row['gpu_valid'] == '1' and row['stage'] == view['stage'], 'Invalid live GPU/context sample')
        for field in ('player', 'eye'):
            need(sum((a-b)**2 for a, b in zip(vector(row, field), vector(view, field))) <= 1.0001,
                 'Camera/player moved during baseline')
        need(sum(a*b for a, b in zip(vector(row, 'forward'), vector(view, 'forward'))) >= .99979,
             'Camera turned during baseline')
    need(original['gpu_valid'] == 1 and 0 < elapsed(original['finish_us'], original['begin_us']) < 10000000,
         'Invalid retained-frame completion timestamp')
    need(elapsed(original['finish_us'], original['tail_us']) <= elapsed(original['finish_us'], original['begin_us']),
         'Retained-frame timestamp order')
    live_timeline = [timeline({k: row[k] for k in TIMING}) for row in live]
    live_summary = summarize(live_timeline)
    live_summary['list_lifetime_ms'] = stats([elapsed(int(r['gpu_finish_us']), int(r['gpu_begin_us'])) for r in live])
    trace = rows['DRAW']
    need(len(trace) == draws and len(rows['PREFIX']) == points, 'Incomplete draw/prefix inventory')
    last_offset = -1
    for i, row in enumerate(trace):
        offset = int(row['offset'])
        need(int(row['index']) == i and last_offset <= offset < size and offset % 4 == 0, 'Invalid draw ordering')
        need(0 <= int(row['section']) < len(SECTIONS) and 0 <= int(row['group']) < len(GROUPS), 'Unknown draw scope')
        need(row['kind'] in ('1', '2') and row['material'] in ('0', '1', '2'), 'Unknown draw/material kind')
        last_offset = offset
    executions = defaultdict(list)
    for row in rows['EXECUTION']:
        executions[int(row['prefix'])].append({k: int(v) for k, v in row.items()})
    need(set(executions) == set(range(points)), 'Missing/extra prefix execution')
    prefixes = []; previous_draws = 0; previous_offset = -1; totals = defaultdict(float)
    full_values = []
    for i, row in enumerate(rows['PREFIX']):
        offset, upto = int(row['offset']), int(row['draws'])
        need(int(row['index']) == i and int(row['samples']) == 8, 'Incomplete prefix schedule')
        need(previous_offset < offset <= size - 16 and offset % 4 == 0 and previous_draws <= upto <= draws,
             'Prefix order/bounds mismatch')
        need(all(previous_offset <= int(d['offset']) < offset for d in trace[previous_draws:upto]), 'Draw/prefix range mismatch')
        samples = executions[i]
        need(len(samples) == 8 and {(r['round'], r['sample']) for r in samples} == {(r, s) for r in range(2) for s in range(4)},
             'Missing/duplicate/reordered execution')
        need(all(0 < r['us'] < 10000000 and 0 < r['full_us'] < 10000000 for r in samples), 'Invalid execution duration')
        full_values.extend(r['full_us'] for r in samples)
        prefix = dict(index=i, offset=offset, draw_range=[previous_draws, upto], cumulative_ms=stats([r['us'] for r in samples]),
                      by_round_ms=[stats([r['us'] for r in samples if r['round'] == rnd]) for rnd in range(2)])
        delta = round(prefix['cumulative_ms']['median'] - prefixes[-1]['cumulative_ms']['median'], 6) if i else None
        prefix['increment_estimate_ms'] = delta
        prefix['increment_by_round_ms'] = [round(prefix['by_round_ms'][r]['median'] - prefixes[-1]['by_round_ms'][r]['median'], 6)
                                           for r in range(2)] if i else None
        kinds = Counter(f"{SECTIONS[int(d['section'])]}/{GROUPS[int(d['group'])]}" for d in trace[previous_draws:upto])
        prefix['scopes'] = dict(kinds)
        prefix['materials'] = [dict(material=k[0], bank=k[1], batch=k[2], texture=k[3], submissions=n)
                               for k, n in Counter((d['material'], d['bank'], d['batch'], d['texture'])
                                                   for d in trace[previous_draws:upto]).items()]
        if delta is not None:
            totals[next(iter(kinds)) if len(kinds) == 1 else 'mixed_or_state_only'] += delta
        prefixes.append(prefix); previous_draws = upto; previous_offset = offset
    need(int(rows['PREFIX'][0]['draws']) == 0 and previous_draws == draws, 'Prefixes do not cover whole scene')
    warnings = []
    for p in prefixes:
        a, b = (r['median'] for r in p['by_round_ms'])
        if abs(a-b) > max(.5, .1 * max(a, b)):
            warnings.append(f"Prefix {p['index']} has forward/reverse timing drift")
    return dict(path=str(path), build=header['build'], valid=True, health=health, view=view, live=live_summary,
                original=original, image_checks=int(replay['checks']), draws=draws, list_bytes=size,
                prepared_full_ms=stats(full_values), empty_prefix_ms=prefixes[0]['cumulative_ms'],
                prefixes=prefixes, scope_increment_estimates_ms=dict(totals), warnings=warnings)


def compare(first, second):
    need(first['build'] == second['build'] and first['health'] == second['health'], 'Captures use different build/ME/clock state')
    need(first['view']['stage'] == second['view']['stage'], 'Captures are in different stages')
    scopes = first['scope_increment_estimates_ms'].keys() | second['scope_increment_estimates_ms'].keys()
    return dict(order='first minus second',
                live_finish_gap_ms=first['live']['mean_ms']['finish_observed'] - second['live']['mean_ms']['finish_observed'],
                live_list_lifetime_gap_ms=first['live']['list_lifetime_ms']['median'] - second['live']['list_lifetime_ms']['median'],
                prepared_full_gap_ms=first['prepared_full_ms']['median'] - second['prepared_full_ms']['median'],
                scope_increment_gap_estimates_ms={s: first['scope_increment_estimates_ms'].get(s, 0) - second['scope_increment_estimates_ms'].get(s, 0)
                                                 for s in sorted(scopes)})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', type=Path, nargs='+')
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    captures = [capture(p) for p in args.captures]
    result = dict(captures=captures, limits=LIMITS)
    if len(captures) == 2:
        result['comparison'] = compare(*captures)
    text = json.dumps(result, indent=2) + '\n'
    if args.out:
        args.out.write_text(text)
    else:
        print(text, end='')


if __name__ == '__main__':
    main()
