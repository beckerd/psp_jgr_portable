#!/usr/bin/env python3
"""Compare whole-frame timing from one PSP city-publication schedule sweep."""
import argparse
import json
from pathlib import Path

ORDER = (0, 1, 2, 2, 1, 0)
NAMES = ('streamed', 'whole_city', 'chunks64')


def fields(line):
    return dict(part.split('=', 1) for part in line.split()[1:] if '=' in part)


def analyze(text):
    lines = text.splitlines()
    header = next((fields(s) for s in lines if s.startswith('JGR_GE_SCHEDULE ')), None)
    end = next((fields(s) for s in lines if s.startswith('END ')), None)
    if not header or header.get('version') != '1' or not end:
        raise ValueError('Missing or unsupported capture header/footer')
    if end.get('complete') != '1' or end.get('error') != '0' or end.get('blocks') != '6':
        raise ValueError('Incomplete/cancelled capture: '+str(end))
    blocks = [fields(s) for s in lines if s.startswith('BLOCK ')]
    if len(blocks) != 6:
        raise ValueError('Expected six balanced blocks')
    samples = []
    for index, b in enumerate(blocks):
        n = int(b['frames'])
        if int(b['index']) != index or int(b['mode']) != ORDER[index] or n != 60:
            raise ValueError('Wrong schedule, sample count or block order')
        if int(b['last'])-int(b['first']) != n-1:
            raise ValueError('Nonconsecutive measured gameplay frames')
        if float(b['eye_drift']) > 4.001 or float(b['forward_drift']) > .02001:
            raise ValueError('Camera moved outside the capture tolerance')
        vectors = {k: [int(v) for v in b[k].split(',')]
                   for k in ('cpu_us', 'player_us', 'render_us', 'city_work')}
        for k, length in (('cpu_us', 22), ('player_us', 8), ('render_us', 17), ('city_work', 8)):
            if len(vectors[k]) != length or any(v < 0 for v in vectors[k]):
                raise ValueError('Invalid metric vector: '+k)
        c, p, r = vectors['cpu_us'], vectors['player_us'], vectors['render_us']
        if abs(sum(p)-c[1]) > 5 or sum(r[7:]) > c[9]+c[15] or sum(r[:7]) > c[12]:
            raise ValueError('Nested CPU scopes do not reconcile')
        elapsed, ge, blank = (int(b[k]) for k in ('elapsed_us', 'ge_us', 'vblank_us'))
        if elapsed <= 0 or ge < 0 or blank < 0 or ge+blank > elapsed:
            raise ValueError('Impossible presentation timing')
        ticks = int(b['ticks'])
        ms = lambda v: v/(1000*n)
        samples.append(dict(index=index, mode=ORDER[index], name=NAMES[ORDER[index]], frames=n,
            elapsed_us=elapsed, fps=1e6*n/elapsed, frame_ms=ms(elapsed), ready_ms=ms(elapsed-blank),
            cpu_ms=ms(sum(c)), city_ms=ms(c[9]+c[15]), geometry_ms=ms(r[13]),
            noncity_ms=ms(sum(c)-c[9]-c[15]), player_ms=ms(c[1]),
            player_per_tick_ms=c[1]/(1000*ticks) if ticks else None, ticks_per_frame=ticks/n,
            logic_ms=ms(sum(c[:7])), draw_ms=ms(sum(c[7:])), props_ms=ms(c[10]),
            characters_ms=ms(c[11]+c[20]), effects_ms=ms(c[12]), hud_ms=ms(c[13]),
            ge_wait_ms=ms(ge), vblank_ms=ms(blank), observer_ms=ms(int(b['observer_us'])),
            publications_per_frame=int(b['publications'])/n, pedestrians_per_frame=int(b['pedestrians'])/n,
            gpu_start_busy_frames=int(b['gpu_start_busy']), gpu_end_busy_frames=int(b['gpu_end_busy']),
            gpu_start_stalled_frames=int(b['gpu_start_stalled']), gpu_end_stalled_frames=int(b['gpu_end_stalled']),
            gpu_missing_frames=int(b['gpu_missing']), eye=b['eye'], forward=b['forward'],
            clip_bits=b['clip_bits'], city_work_per_frame=[v/n for v in vectors['city_work']]))
    modes = []
    for mode, name in enumerate(NAMES):
        group = [s for s in samples if s['mode'] == mode]
        metrics = [k for k, v in group[0].items() if isinstance(v, (float, int)) and
                   k not in ('mode', 'index', 'frames', 'elapsed_us')]
        average = {k: sum(s[k] for s in group)/len(group) for k in metrics}
        average['fps'] = 1e6*sum(s['frames'] for s in group)/sum(s['elapsed_us'] for s in group)
        modes.append(dict(mode=mode, name=name, frames=120, averages=average,
                          blocks=[s['index'] for s in group],
                          frame_ms_range=[min(s['frame_ms'] for s in group), max(s['frame_ms'] for s in group)]))
    return dict(build=header['build'], stage=header['stage'], modes=modes, blocks=samples,
        identical_first_clip=len({s['clip_bits'] for s in samples}) == 1,
        city_draws_range=[min(s['city_work_per_frame'][0] for s in samples), max(s['city_work_per_frame'][0] for s in samples)],
        limits=[
            'Live simulation, NPCs, traffic and ME work continue; the reversed order balances linear drift but is not a deterministic replay.',
            'First-view clip bits and workload counts support comparability; eye/facing drift is also bounded across measured frames.',
            'GPU polls observe the previous submitted list at player entry/exit; they do not measure total GPU busy time.',
            'CPU scopes describe the submitted frame; presentation can overlap the following frame\'s logic. Compare sustained windows.',
            'Observer aggregation overhead is reported; two GPU polls per frame are included in the measured workload.',
            'A city-only saving is not a win if total CPU or presentation time worsens.',
        ])


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    p.add_argument('--out', type=Path)
    args = p.parse_args()
    report = json.dumps(analyze(args.capture.read_text()), indent=2)+'\n'
    if args.out: args.out.write_text(report)
    else: print(report, end='')


if __name__ == '__main__': main()
