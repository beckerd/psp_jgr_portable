#!/usr/bin/env python3
"""Resolve a PSP city search to admitted materials, batches and source objects."""
import argparse
import json
from pathlib import Path
from statistics import mean, median


def matches(node, batch):
    value = int(batch['material'] if int(node['kind']) == 1 else batch['id'])
    return int(node['low']) <= value <= int(node['high']) and (
        int(node['kind']) == 1 or int(batch['material']) == int(node['material']))


def analyze(path):
    rows = {}
    for line in Path(path).read_text().splitlines():
        words = line.split()
        if words:
            rows.setdefault(words[0], []).append(dict(w.split('=', 1) for w in words[1:] if '=' in w))
    if rows.get('END', [{}])[-1].get('complete') != '1':
        raise ValueError('Incomplete report write')
    header = rows['JGR_CITY_HUNT'][0]
    if header.get('version') != '1' or rows['METHOD'][0].get('suppression') != 'scissor_1x1':
        raise ValueError('Unsupported city hunt format')
    complete = header['completed'] == '1'
    expected, size = int(header['windows']), int(header['samples'])
    if not 3 <= expected <= 96 or size != 8:
        raise ValueError('Invalid search capacity')
    nodes = {int(n['id']): n for n in rows.get('NODE', [])}
    if len(nodes) != len(rows.get('NODE', [])) or any(int(n['kind']) not in (1, 2) for n in nodes.values()):
        raise ValueError('Invalid node identity')
    samples = rows.get('SAMPLE', [])
    windows = {}
    for raw in rows.get('WINDOW', []):
        index, node = int(raw['index']), int(raw['node'])
        if not 0 <= index < expected or index in windows or (node != -1 and node not in nodes):
            raise ValueError('Invalid window identity')
        ss = [s for s in samples if int(s['window']) == index]
        if len(ss) != int(raw['frames']) or not 0 < len(ss) <= size or len({s['frame'] for s in ss}) != len(ss):
            raise ValueError('Invalid window samples')
        spans = [(int(s['gpu_finish_us'])-int(s['gpu_begin_us'])) & 0xffffffff for s in ss if int(s['gpu_valid'])]
        if any(t > 1000000 for t in spans):
            raise ValueError('Invalid GE timestamp order/range')
        gpu = median(spans) if spans else None
        mad = median(abs(t-gpu) for t in spans) if spans else None
        busy = mean(int(s['present_us'])-int(s['vblank_us']) for s in ss)
        if int(raw['metric_valid']) and (len(spans) != size or abs(gpu-float(raw['median_gpu_us'])) > 1 or abs(mad-float(raw['mad_gpu_us'])) > 1):
            raise ValueError('Recorded search metric differs from samples')
        windows[index] = {'index': index, 'node': node, 'frames': len(ss),
            'gpu_valid_samples': len(spans), 'median_gpu_ms': gpu/1000 if gpu is not None else None,
            'mad_gpu_ms': mad/1000 if mad is not None else None, 'before_vblank_ms': busy/1000,
            'fps': 1e6/mean(int(s['present_us']) for s in ss),
            'logic_ms': mean(int(s['logic_us']) for s in ss)/1000,
            'submit_ms': mean(int(s['submit_us']) for s in ss)/1000,
            'ticks_per_frame': mean(int(s['ticks']) for s in ss),
            'selected_batches_per_frame': int(raw['selected_batches'])/len(ss),
            'city_visits_per_frame': int(raw['city_visits'])/len(ss),
            'player': raw['player'], 'eye': raw['eye'], 'forward': raw['forward'],
            'player_drift': float(raw['player_drift']), 'eye_drift': float(raw['eye_drift']),
            'angle_drift': float(raw['angle_drift'])}
    if any(int(s['window']) not in windows for s in samples):
        raise ValueError('Orphan sample')
    if complete and (len(windows) != expected or any(w['frames'] != size for w in windows.values())):
        raise ValueError('Completed search is missing windows')
    trials = []
    for index, w in windows.items():
        if w['node'] < 0 or index-1 not in windows or index+1 not in windows:
            continue
        a, b = windows[index-1], windows[index+1]
        if a['node'] != -1 or b['node'] != -1:
            raise ValueError('Trial is not surrounded by normal-render baselines')
        if any(x['frames'] != size or x['gpu_valid_samples'] != size for x in (a, w, b)):
            continue
        saving = (a['median_gpu_ms']+b['median_gpu_ms'])/2-w['median_gpu_ms']
        noise = max(.350, abs(a['median_gpu_ms']-b['median_gpu_ms'])+a['mad_gpu_ms']+b['mad_gpu_ms']+2*w['mad_gpu_ms'])
        warnings = []
        if abs(a['before_vblank_ms']-b['before_vblank_ms']) > 2:
            warnings.append('Adjacent baseline work differs by more than 2 ms')
        if not w['selected_batches_per_frame']:
            warnings.append('No city batches matched this selector')
        if len({(x['player'], x['eye'], x['forward']) for x in (a, w, b)}) != 1:
            warnings.append('Camera/player changed across comparison')
        if max(x['city_visits_per_frame'] for x in (a, w, b))-min(x['city_visits_per_frame'] for x in (a, w, b)) > 1:
            warnings.append('Admitted city workload changed')
        trials.append({'window': index, 'node': w['node'], 'gpu_saved_ms': saving,
            'noise_gate_ms': noise, 'above_noise_gate': saving > noise,
            'work_saved_ms': (a['before_vblank_ms']+b['before_vblank_ms'])/2-w['before_vblank_ms'],
            'warnings': warnings})
    batches = rows.get('CITY_BATCH', [])
    if len({b['id'] for b in batches}) != len(batches):
        raise ValueError('Duplicate inventory batch')
    candidates = []
    for index, node in nodes.items():
        if node['tested'] != '1' or node['expanded'] != '0' or not int(node['count']):
            continue
        selected = [b for b in batches if matches(node, b)]
        ids = {b['id'] for b in selected}
        candidates.append({'node': index, 'kind': 'material_group' if int(node['kind']) == 1 else 'batch_group',
            'count': int(node['count']), 'inherited_score': node['inherited'] == '1',
            'search_gpu_saved_ms': float(node['saved_us'])/1000, 'search_noise_gate_ms': float(node['noise_us'])/1000,
            'materials': sorted({int(b['material']) for b in selected}),
            'batches': selected, 'owners': [o for o in rows.get('CITY_OWNER', []) if o['batch'] in ids]})
    candidates.sort(key=lambda c: -c['search_gpu_saved_ms'])
    final = int(header['final_node'])
    verified = [t for t in trials if t['node'] == final and t['window'] in (expected-4, expected-2)]
    confirmed = complete and len(verified) == 2 and all(t['above_noise_gate'] and not t['warnings'] for t in verified)
    return {'build': header['build'], 'complete': complete, 'reason': header['reason'],
        'health': rows.get('HEALTH', [{}])[0], 'inventory': rows.get('CITY_INVENTORY', [{}])[0],
        'final_node': final, 'final_repeated_above_noise_gate': confirmed, 'verification': verified,
        'candidates': candidates, 'trials': trials, 'windows': list(windows.values()), 'nodes': list(nodes.values()),
        'notes': ['Search ranks masked GE list lifetime, including CPU feed stalls and callback latency; this is not GPU busy time.',
                  'Simulation, ME work, CPU preparation, vertex work and draw commands remain enabled.',
                  'Masking removes depth writes as well as pixels. Costs are not additive.',
                  'The noise gate is a search heuristic, not a statistical confidence interval.',
                  'Bounded best-first search may finish with several unresolved groups; a final candidate is not proof of a unique global culprit.',
                  'Inventory records admitted source batches; clipping may emit fewer triangles, and shared geometry can have multiple owners.']}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', type=Path);parser.add_argument('--out', type=Path)
    args = parser.parse_args();text = json.dumps(analyze(args.report), indent=2)+'\n'
    if args.out: args.out.write_text(text)
    else: print(text, end='')


if __name__ == '__main__':
    main()
