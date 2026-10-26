#!/usr/bin/env python3
"""Compare two manual PSP view captures without mixing coarse and fine timers."""
import argparse
import json
import math
from pathlib import Path


def rows(path):
    result = {}
    for line in Path(path).read_text().splitlines():
        words = line.split()
        if words:
            values = dict(word.split('=', 1) for word in words[1:] if '=' in word)
            result.setdefault(words[0], []).append(values)
    if result.get('END', [{}])[-1].get('complete') != '1':
        raise ValueError(f'Incomplete capture: {path}')
    if 'JGR_VIEW_CAPTURE' not in result:
        raise ValueError(f'Not a manual view capture: {path}')
    return result


def vector(value):
    return tuple(float(x) for x in value.split(','))


def summarize(data, detailed):
    history = {int(r['frame']): r for r in data.get('HISTORY', [])}
    views = {int(r['frame']): r for r in data.get('HISTORY_VIEW', [])}
    request = int(data['CAPTURE'][0]['request_frame'])
    ids = [i for i in history if i in views and int(views[i]['level']) == (2 if detailed else 0)
           and (i > request if detailed else i <= request)]
    ids = ids[-(8 if detailed else 32):]
    elapsed = sum(int(history[i]['present_us']) for i in ids)
    out = {'frames': len(ids), 'fps': len(ids)*1e6/elapsed if elapsed else None,
           'frame_ms': elapsed/1000/len(ids) if ids else None}
    if not ids:
        return out
    out['mean_ms'] = {key: sum(int(history[i][key]) for i in ids)/1000/len(ids)
                      for key in ('logic_us', 'submit_us', 'ge_us', 'vblank_us', 'log_us')}
    for tag in ('HISTORY_CPU', 'HISTORY_PLAYER', 'HISTORY_PROPS'):
        records = {int(r['frame']): r for r in data.get(tag, [])}
        if all(i in records for i in ids):
            out[tag.removeprefix('HISTORY_').lower()+'_ms'] = {
                key: sum(int(records[i][key]) for i in ids)/1000/len(ids)
                for key in records[ids[0]] if key != 'frame'}
    out['me_wait_ms'] = {key: sum(int(views[i][key]) for i in ids)/1000/len(ids)
                         for key in ('ped_wait_us', 'render_wait_us', 'traffic_wait_us')}
    out['ticks_per_frame'] = sum(int(views[i]['ticks']) for i in ids)/len(ids)
    out['city_triangles'] = sum(int(history[i]['stage_tris']) for i in ids)/len(ids)
    out['city_bank_draws'] = sum(int(history[i]['stage_draws']) for i in ids)/len(ids)
    for key in ('player', 'eye'):
        points = [vector(history[i][key]) for i in ids]
        out[key+'_max_distance_from_last'] = max(math.dist(p, points[-1]) for p in points)
    directions = [vector(views[i]['forward']) for i in ids]
    last = directions[-1]
    out['max_camera_angle_from_last_degrees'] = max(
        math.degrees(math.acos(max(-1., min(1., sum(a*b for a,b in zip(v,last))/
                                          max(1e-20, math.sqrt(sum(a*a for a in v)*sum(a*a for a in last)))))))
        for v in directions)
    return out


def capture(path):
    data = rows(path)
    shot = data.get('SCREENSHOT', [{}])[0]
    raw = Path(path).with_name(shot.get('path', 'missing.raw'))
    return {
        'path': str(path), 'build': data['JGR_VIEW_CAPTURE'][0]['build'],
        'context': data['CONTEXT'][0], 'camera': data['CAMERA'][0],
        'baseline': summarize(data, False), 'detailed': summarize(data, True),
        'screenshot_complete': raw.is_file() and raw.stat().st_size == 512*272*4
                               and shot.get('result') == str(512*272*4),
        'city_resources': data.get('SPIKE_STAGE_RESOURCES', [{}])[0],
        'city_draw_list': data.get('SPIKE_STAGE_DRAW_LIST', [{}])[0],
        'last_frame_city_timing': data.get('CITY_TIMING', [{}])[0],
        'last_frame_city_phases_us': data.get('CITY_PHASE_US', [{}])[0],
        'last_frame_city_work': data.get('CITY_WORK', [{}])[0],
        'last_frame_city_drawn': data.get('CITY_DRAWN', [{}])[0],
        'last_frame_me': data.get('ME_FRAME', [{}])[0],
        'me_available': data.get('ME_SUBMITTED', [{}])[0].get('available'),
        'audio_me_enabled': data.get('AUDIO_SUBMITTED', [{}])[0].get('enabled'),
        'me_stop': data.get('ME_STOP', [{}])[0],
        'audio_health': data.get('AUDIO_HEALTH', [{}])[0],
        'memory': data.get('MEMORY', [{}])[0],
        'eligible_city_objects': [int(r['id']) for r in data.get('SPIKE_STAGE_OBJECT', [])
                                  if r.get('eligible') == '1'],
    }


def compare(first, second):
    a, b = capture(first), capture(second)
    return {'first': a, 'second': b, 'same_build': a['build'] == b['build'],
            'me_path_active_in_both': all(x['me_available'] == '1' and x['audio_me_enabled'] == '1'
                                          for x in (a, b)),
            'matching_settings': {key: a['context'].get(key) == b['context'].get(key)
                                  for key in ('stage', 'mission', 'set', 'cull', 'wire', 'vsync')},
            'city_objects_only_first': sorted(set(a['eligible_city_objects'])-set(b['eligible_city_objects'])),
            'city_objects_only_second': sorted(set(b['eligible_city_objects'])-set(a['eligible_city_objects'])),
            'notes': ['Baseline retains coarse diagnostic timers; it is not the timers-off release.',
                      'Detailed samples enable city and actor timers; compare them separately.',
                      'GPU wait is residual wait after CPU overlap, not total GPU execution time.',
                      'ME-off captures cannot measure the intended ME build; inspect me_path_active_in_both.',
                      'Player/prop children and ME waits are subsets; do not add them to their parent phases.',
                      'Check camera/player movement and screenshots before treating views as stationary.']}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('first', type=Path)
    parser.add_argument('second', type=Path)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    result = json.dumps(compare(args.first, args.second), indent=2)+'\n'
    if args.out:
        args.out.write_text(result)
    else:
        print(result, end='')


if __name__ == '__main__':
    main()
