#!/usr/bin/env python3
"""Analyze the live PSP raster-isolation sweep; positive deltas mean saved time."""
import argparse
import json
import math
from statistics import median
from pathlib import Path

CPU = 'logic_other player rivals npcs mission cans gangs draw_other sky city props actors effects hud tags city_prepare ped_proxies ped_occlusion pose_prepare ped_queue npc_draw ped_submit'.split()
PLAYER = 'remainder npc_wait world traffic prop_contacts vehicle_contacts camera audio'.split()
PROPS = 'remainder placed traffic doors_barriers other_scenery combat'.split()
ACTOR = 'queued drawn culled late unavailable prepare_us submit_us drain_us'.split()
MASKS = [0, 1, 0, 2, 0, 4, 0, 8, 0, 31, 0, 0, 31, 0, 8, 0, 4, 0, 2, 0, 1, 0]
GPU_TARGETS = [32768, 256, 1, 4, 2, 16, 8, 512, 1024, 2048, 4096, 8192, 16384, 31]
GPU_GROUPS = 'pickups player_skate_fire_splash spray_mist_bubble world_graffiti floating_arrows actor_tags_counters'.split()
GPU_MASKS = [0] + [v for mode in GPU_TARGETS for v in (mode, 0)] + [0] + [v for mode in reversed(GPU_TARGETS) for v in (mode, 0)]


def gpu_focus_window(rows, index, mode, count):
    records = [r for r in rows.get('GPU_TEXTURE', []) if int(r['window']) == index]
    if len(records) != 1 or int(records[0]['frames']) != count:
        raise ValueError('Missing GPU texture proof')
    r = records[0]
    if int(r['disabled']) != (int(r['eligible']) if mode == 256 else 0):
        raise ValueError('GPU texture override mismatch')
    result = {'texture': {k + '_per_frame': int(r[k]) / count for k in ('eligible', 'triangles', 'disabled')}, 'groups': {}}
    records = [r for r in rows.get('GPU_GROUP', []) if int(r['window']) == index]
    if len(records) != 6 or {int(r['group']) for r in records} != set(range(6)):
        raise ValueError('Missing or duplicate GPU group proof')
    for r in records:
        avg = int(r['calls']) / count
        if not 0 <= int(r['min_calls']) <= avg <= int(r['max_calls']):
            raise ValueError('Invalid GPU group call range')
        result['groups'][GPU_GROUPS[int(r['group'])]] = {
            **{k + '_per_frame': int(r[k]) / count for k in ('calls', 'bytes', 'visits')},
            'min_calls': int(r['min_calls']), 'max_calls': int(r['max_calls'])}
    return result


def elapsed(end, start):
    return (int(end) - int(start)) & 0xffffffff


def signed_delta(end, start):
    return ((int(end) - int(start) + 0x80000000) & 0xffffffff) - 0x80000000


def vector(value):
    return [float(x) for x in value.split(',')]


def angle(a, b):
    divisor = math.sqrt(sum(x*x for x in a)*sum(x*x for x in b))
    return math.degrees(math.acos(max(-1., min(1., sum(x*y for x, y in zip(a,b))/divisor)))) if divisor else 180.


HYP_PHASES='setup source frustum occlusion traversal material geometry indices submission instance'.split()
HYP_WORK='fast_triangles tested_triangles rejected_triangles clipped_triangles clipped_vertices classified_vertices scalar_vertices draw_calls cached_calls material_calls joined_draws joined_index_bytes index_cache_hits clip_reject_tests clip_reject_hits prop_instance_draws'.split()

def hypothesis_window(rows,index,mode,samples):
    def record(tag):
        found=[r for r in rows.get(tag,[]) if int(r['window'])==index]
        if len(found)!=1:raise ValueError('Missing/duplicate hypothesis window record: '+tag)
        return found[0]
    n=len(samples);h=record('CITY_HYP');phase=record('HYP_PHASE_US');calls=record('HYP_PHASE_CALLS');work=record('HYP_WORK')
    values={name:int(phase['v'+str(i)]) for i,name in enumerate(HYP_PHASES)}
    if any(v<0 for v in values.values()) or sum(values.values())!=int(h['prepare_us'])+int(h['draw_us']):
        raise ValueError('Unbalanced exclusive CPU timings')
    if int(h['errors']) or int(h['enabled_frames'])!=(n if mode else 0):
        raise ValueError('Invalid selective profile enablement/errors')
    allowed={'setup','traversal','geometry','indices'} if mode==64 else {'setup','traversal','material','submission'} if mode==128 else set()
    if any(value for key,value in values.items() if key not in allowed):raise ValueError('Unexpected active profile phase')
    ss=[r for r in rows.get('HYP_SAMPLE',[]) if int(r['window'])==index]
    if len(ss)!=n or {r['frame'] for r in ss}!={r['frame'] for r in samples} or any(int(r['mode'])!=mode or int(r['errors']) for r in ss):
        raise ValueError('Hypothesis sample identity/count/error mismatch')
    fields={'geometry_us':'geometry','index_us':'indices','material_us':'material','submit_us':'submission'}
    for key,name in fields.items():
        if sum(int(r[key]) for r in ss)!=values[name]:raise ValueError('Hypothesis sample/window phase mismatch')
    for key,total in [('draw_us','draw_us'),('reads','reads')]:
        if sum(int(r[key]) for r in ss)!=int(h[total]):raise ValueError('Hypothesis sample/window total mismatch')
    if not mode and int(h['reads']):raise ValueError('Timers-off baseline read fine clocks')
    target=[int(r['geometry_us'])+int(r['index_us']) if mode==64 else int(r['material_us'])+int(r['submit_us']) if mode==128 else 0 for r in ss]
    ordered=sorted(target)
    return {'phase_ms':{k:v/(n*1000) for k,v in values.items()},
            'phase_calls_per_frame':{name:int(calls['v'+str(i)])/n for i,name in enumerate(HYP_PHASES)},
            'work_per_frame':{name:int(work['v'+str(i)])/n for i,name in enumerate(HYP_WORK)},
            'target_mean_ms':sum(target)/(n*1000),'target_median_ms':median(target)/1000,
            'target_p95_ms':ordered[max(0,math.ceil(n*.95)-1)]/1000,'target_max_ms':max(target)/1000,
            'profiled_city_draw_ms':int(h['draw_us'])/(n*1000),'clock_reads_per_frame':int(h['reads'])/n,
            'calibration_steps':int(h['calibration_steps']),'calibration_us':int(h['calibration_us'])}


def rival_window(rows, index, mode, samples):
    frames = [r for r in rows.get('RIVAL_FRAME', []) if int(r['window']) == index]
    actors = [r for r in rows.get('RIVAL_ACTOR', []) if int(r['window']) == index]
    if len(frames) != len(samples) or {r['frame'] for r in frames} != {s['frame'] for s in samples}:
        raise ValueError('Rival frame identity/count mismatch')
    totals = dict.fromkeys(('calls', 'words', 'batches', 'vertices', 'triangles', 'direct_draws', 'blocked_calls', 'blocked_draws'), 0)
    signatures, identities, fallback, empty = set(), set(), 0, 0
    for r in frames:
        if int(r['mode']) != mode or int(r['overflow']) or not 0 <= int(r['count']) <= 4:
            raise ValueError('Rival mode/scope/capacity mismatch')
        group = [a for a in actors if a['frame'] == r['frame']]
        if len(group) != int(r['count']):
            raise ValueError('Rival actor count mismatch')
        owners, work = set(), []
        for a in group:
            a = {k:int(v) for k,v in a.items()}
            owner = (a['slot'], a['member'])
            if owner in owners or a['kind'] not in (18,19,20) or a['handled'] not in (0,1):
                raise ValueError('Rival identity/handling mismatch')
            owners.add(owner)
            identities.add((a['slot'], a['member'], a['kind'], a['model']))
            if a['blocked_calls'] != (a['calls'] if mode else 0) or a['blocked_draws'] != (a['direct_draws'] if mode else 0):
                raise ValueError('Rival command suppression mismatch')
            if a['calls'] > 1 or (a['calls'] and (not a['handled'] or not a['words'] or not a['batches'])):
                raise ValueError('Rival ME packet proof missing')
            if (not a['calls'] and any(a[k] for k in ('words','batches','vertices','triangles'))) or (a['handled'] and a['direct_draws']):
                raise ValueError('Rival packet/work mismatch')
            for k in totals:totals[k] += a[k]
            work.append(tuple(a[k] for k in ('slot','member','kind','model','handled','calls','words','batches','vertices','triangles','direct_draws')))
        fallback += any(int(a['direct_draws']) for a in group)
        empty += not any(int(a['calls']) or int(a['direct_draws']) for a in group)
        signatures.add(tuple(sorted(work)))
    if len(actors) != sum(int(r['count']) for r in frames):
        raise ValueError('Orphan rival actor records')
    warnings = []
    if fallback:warnings.append('CPU fallback present: full ME packet removal not isolated in every frame')
    if empty:warnings.append('Target rivals absent or culled in some frames; no cost established for those frames')
    return {'identities': sorted(identities), 'work_signatures': sorted(signatures),
            'per_frame': {k:v/len(samples) for k,v in totals.items()},
            'fallback_frames': fallback, 'empty_frames': empty, 'warnings': warnings}


def traffic_window(rows, index, mode, samples):
    fields = 'frames candidates source_rejected frustum_rejected close_kept drawn near_drawn far_drawn posed_bones triangles us sample_prepares bounds_prepares state_batches distance_rejected'.split()
    records = {}
    for tag in ('TRAFFIC_FRAME', 'TRAFFIC_WORK'):
        records[tag] = [r for r in rows.get(tag, []) if int(r['window']) == index]
        if len(records[tag]) != len(samples) or len({r['frame'] for r in records[tag]}) != len(samples):
            raise ValueError('Missing or duplicate traffic proof')
        if {r['frame'] for r in records[tag]} != {r['frame'] for r in samples}:
            raise ValueError('Traffic frame identity mismatch')
    work = {r['frame']: r for r in records['TRAFFIC_WORK']}
    off = int(mode == 131072)
    for r in records['TRAFFIC_FRAME']:
        p = {k: int(work[r['frame']][k]) for k in fields}
        if min(p.values()) < 0 or int(r['mode']) != mode or int(r['calls']) != 1 or int(r['skipped']) != off:
            raise ValueError('Traffic scope mismatch')
        if off and (any(p.values()) or int(r['submitted_calls'])):
            raise ValueError('Traffic bypass performed render work')
        if not off and (p['frames'] != 1 or p['drawn'] != p['near_drawn'] + p['far_drawn'] or
                        p['candidates'] != p['distance_rejected'] + p['source_rejected'] + p['frustum_rejected'] + p['drawn']):
            raise ValueError('Traffic workload counters do not balance')
    ordered = sorted(records['TRAFFIC_FRAME'], key=lambda r: int(r['frame']))
    if any(elapsed(b['world_tick'], a['world_tick']) > 10000 for a,b in zip(ordered,ordered[1:])):
        raise ValueError('Traffic clock reset during window')
    span = elapsed(ordered[-1]['world_tick'], ordered[0]['world_tick'])
    if span > 10000:raise ValueError('Traffic clock reset during window')
    warnings = []
    if len(samples)>1 and not span:warnings.append('Traffic simulation did not advance during window')
    active = [int(r['active']) for r in ordered]
    if not max(active):warnings.append('No active traffic in this window')
    counts = [int(r['drawn']) for r in work.values()]
    return {'work_per_frame': {k: sum(int(r[k]) for r in work.values())/len(samples) for k in fields if k != 'us'},
            'render_scope_ms': sum(int(r['us']) for r in work.values())/len(samples)/1000,
            'submitted_calls_per_frame': sum(int(r['submitted_calls']) for r in ordered)/len(samples),
            'drawn_min': min(counts), 'drawn_max': max(counts), 'active_min': min(active), 'active_max': max(active),
            'world_ticks_between_samples': span, 'warnings': warnings}


def analyze(path):
    rows = {}
    for line in Path(path).read_text().splitlines():
        words = line.split()
        if words:
            rows.setdefault(words[0], []).append(dict(w.split('=', 1) for w in words[1:] if '=' in w))
    if rows.get('END', [{}])[-1].get('complete') != '1':
        raise ValueError('Incomplete report write')
    traffic = 'JGR_TRAFFIC_TEST' in rows
    rivals = 'JGR_RIVAL_TEST' in rows
    gpu_focus = 'JGR_GPU_FOCUS' in rows
    hypotheses = 'JGR_CITY_HYPOTHESES' in rows
    submission = rivals or gpu_focus or hypotheses or 'JGR_CITY_SUBMISSION' in rows
    header = rows['JGR_TRAFFIC_TEST' if traffic else 'JGR_RIVAL_TEST' if rivals else 'JGR_GPU_FOCUS' if gpu_focus else 'JGR_CITY_HYPOTHESES' if hypotheses else 'JGR_CITY_SUBMISSION' if submission else 'JGR_RENDER_ISOLATION'][0]
    masks = [0,131072,0,0,131072,0] if traffic else [0,65536,0,0,65536,0] if rivals else GPU_MASKS if gpu_focus else [0,64,0,128,0,0,128,0,64,0] if hypotheses else [0,1,0,32,0,0,32,0,1,0] if submission else MASKS
    method = 'traffic_render_bypass' if traffic else 'rival_command_packets' if rivals else 'gpu_focus' if gpu_focus else 'none' if hypotheses else 'city_submission_comparison' if submission else 'scissor_1x1'
    if hypotheses and rows['METHOD'][0].get('hypotheses')!='selective_cpu_scopes':
        raise ValueError('Unsupported hypothesis method')
    if int(header['windows']) != len(masks) or int(header['samples']) != (24 if gpu_focus else 32 if submission or traffic else 16):
        raise ValueError('Unexpected schedule/sample count')
    if header.get('version') != '1' or rows['METHOD'][0].get('suppression') != method:
        raise ValueError('Unsupported isolation format')
    windows = {}
    for raw in rows.get('WINDOW', []):
        index = int(raw['index'])
        if not 0 <= index < len(masks) or int(raw['mask']) != masks[index] or index in windows:
            raise ValueError('Window identity/order mismatch')
        samples = [s for s in rows.get('SAMPLE', []) if int(s['window']) == index]
        n = len(samples)
        if n != int(raw['frames']) or not 0 < n <= int(header['samples']):
            raise ValueError('Window sample count mismatch')
        if len({s['frame'] for s in samples}) != n:
            raise ValueError('Duplicate submitted frames')
        mean = lambda key: sum(int(s[key]) for s in samples)/n
        times = {k: mean(k)/1000 for k in ('logic_us','submit_us','overlap_logic_us','ge_wait_us','vblank_us','present_us','player_us','traffic_us','contacts_us')}
        times['before_vblank_us'] = times['present_us'] - times['vblank_us']
        gpu = [s for s in samples if int(s['gpu_valid'])]
        if gpu:
            spans = [elapsed(s['gpu_finish_us'], s['gpu_begin_us']) for s in gpu]
            tails = [elapsed(s['gpu_finish_us'], s['gpu_tail_us']) for s in gpu]
            if any(t > 10000000 for t in spans+tails):
                raise ValueError('GPU timestamp order/range invalid')
            times['gpu_list_lifetime_us'] = sum(spans)/len(gpu)/1000
            times['gpu_after_tail_us'] = sum(tails)/len(gpu)/1000
            times['gpu_finish_lead_at_fence_us'] = sum(signed_delta(s['fence_begin_us'],s['gpu_finish_us']) for s in gpu)/len(gpu)/1000
        tick_sum = sum(int(s['ticks']) for s in samples)
        per_tick = {k: sum(int(s[k]) for s in samples)/tick_sum/1000 if tick_sum else None for k in ('logic_us','player_us','traffic_us','contacts_us')}
        w = {'index':index, 'name':raw['name'], 'mask':int(raw['mask']), 'round':int(raw['round']),
             'frames':n, 'fps':1000/times['present_us'] if times['present_us'] else None,
             'mean_ms':{k.removesuffix('_us'):v for k,v in times.items()},
             'per_tick_ms':{k.removesuffix('_us'):v for k,v in per_tick.items()},
             'ticks_per_frame':mean('ticks'), 'overlap_ticks_per_frame':mean('overlap_ticks'),
             'gpu_valid_samples':len(gpu), 'player':vector(raw['player']), 'eye':vector(raw['eye']),
             'forward':vector(raw['forward']), 'player_drift':float(raw['player_drift']),
             'eye_drift':float(raw['eye_drift']), 'angle_drift':float(raw['angle_drift']),
             'stage_triangles_per_frame':int(raw['stage_triangles'])/n,
             'stage_draws_per_frame':int(raw['stage_draws'])/n,'pedestrians_per_frame':int(raw['ped_drawn'])/n}
        for tag, names, output in [('CPU_US',CPU,'cpu_ms'),('PLAYER_US',PLAYER,'player_children_ms'),('PROP_US',PROPS,'prop_children_ms'),('ACTOR',ACTOR,'actor_totals')]:
            record = next((x for x in rows.get(tag,[]) if int(x['window'])==index), None)
            if record:
                w[output] = {name:int(record['v'+str(i)])/(1 if tag=='ACTOR' else n*1000) for i,name in enumerate(names)}
        if submission:
            records = [r for r in rows.get('CITY_SUBMIT', []) if int(r['window'])==index]
            if len(records)!=1 or int(records[0]['frames'])!=n:
                raise ValueError('Missing or mismatched city submission proof')
            r=records[0]
            w['city_submission']={k+'_per_frame':int(r[k])/n for k in ('entries','objects','batches','triangles')}
            w['city_submission'].update(signature=r['signature'],changed=int(r['changed']))
            if int(raw['mask'])==32 and (int(r['batches']) or int(r['triangles'])):
                raise ValueError('Bypass submitted city geometry')
        if rivals:
            w['rivals'] = rival_window(rows, index, int(raw['mask']), samples)
        if traffic:
            w['traffic'] = traffic_window(rows, index, int(raw['mask']), samples)
        if hypotheses:
            w['hypothesis']=hypothesis_window(rows,index,int(raw['mask']),samples)
        if gpu_focus:
            w['gpu_focus'] = gpu_focus_window(rows, index, int(raw['mask']), n)
        windows[index]=w
    complete = header.get('completed')=='1'
    if complete and (len(windows)!=len(masks) or any(w['frames']!=int(header['samples']) for w in windows.values())):
        raise ValueError('Completed sweep is missing samples/windows')
    comparisons=[]
    for index,w in windows.items():
        if not w['mask'] or index-1 not in windows or index+1 not in windows:
            continue
        before,after=windows[index-1],windows[index+1]
        if before['mask'] or after['mask'] or min(before['frames'],w['frames'],after['frames'])!=int(header['samples']):
            continue
        mean = lambda key: (before['mean_ms'][key]+after['mean_ms'][key])/2
        savings={k:mean(k)-v for k,v in w['mean_ms'].items() if k in before['mean_ms'] and k in after['mean_ms']}
        warnings=[]
        drift=max(math.dist(x['player'],w['player'])+x['player_drift'] for x in (before,w,after))
        camera=max(angle(x['forward'],w['forward'])+x['angle_drift'] for x in (before,w,after))
        eye=max(math.dist(x['eye'],w['eye'])+x['eye_drift'] for x in (before,w,after))
        baseline_change=after['mean_ms']['before_vblank']-before['mean_ms']['before_vblank']
        if drift>1 or eye>1 or camera>1:warnings.append('Player/camera moved: comparison is not a matched view')
        if abs(baseline_change)>2:warnings.append('Surrounding baselines differ by more than 2 ms')
        if any(x['gpu_valid_samples']!=x['frames'] for x in (before,w,after)):
            warnings.append('Missing GE finish observations; GPU averages use only valid samples')
        if submission:
            city=[x['city_submission'] for x in (before,w,after)]
            if any(c['changed'] for c in city) or len({(c['signature'],c['entries_per_frame'],c['objects_per_frame']) for c in city})!=1:
                warnings.append('Prepared city admission changed across comparison')
        if rivals:
            for x in (before, w, after):
                warnings.extend(x['rivals']['warnings'])
            signatures = [x['rivals']['work_signatures'] for x in (before, w, after)]
            if any(len(x) != 1 for x in signatures) or not (signatures[0] == signatures[1] == signatures[2]):
                warnings.append('Rival identities/visible workload changed across comparison')
            for field in ('batches_per_frame', 'triangles_per_frame'):
                if len({x['city_submission'][field] for x in (before,w,after)}) != 1:
                    warnings.append('Submitted city geometry changed: '+field)
            if len({x['pedestrians_per_frame'] for x in (before,w,after)}) != 1:
                warnings.append('Live pedestrian workload changed')
        if traffic:
            for x in (before,w,after):warnings.extend(x['traffic']['warnings'])
            if min(before['traffic']['drawn_max'],after['traffic']['drawn_max'])==0:
                warnings.append('Moving vehicles were absent from a surrounding baseline')
            if abs(before['traffic']['work_per_frame']['drawn']-after['traffic']['work_per_frame']['drawn'])>1:
                warnings.append('Visible traffic differs by more than one vehicle between baselines')
            for field in ('stage_triangles_per_frame','stage_draws_per_frame','pedestrians_per_frame'):
                if len({x[field] for x in (before,w,after)})!=1:
                    warnings.append('Other live rendering workload changed: '+field)
            queued=[x.get('actor_totals',{}).get('queued',0)/x['frames'] for x in (before,w,after)]
            if max(queued)-min(queued)>.1:warnings.append('Encounter actor population/visibility changed')
        if hypotheses:
            for field in ('batches_per_frame','triangles_per_frame'):
                if len({x['city_submission'][field] for x in (before,w,after)})!=1:
                    warnings.append('Submitted city geometry changed')
            for field in ('tested_triangles','clipped_triangles','clipped_vertices','draw_calls','classified_vertices'):
                if len({x['hypothesis']['work_per_frame'][field] for x in (before,w,after)})!=1:
                    warnings.append('City geometry work changed: '+field)
        if gpu_focus:
            for field in ('batches_per_frame', 'triangles_per_frame'):
                if len({x['city_submission'][field] for x in (before, w, after)}) != 1:
                    warnings.append('Submitted city geometry changed: ' + field)
            if w['mask'] == 256:
                textures = [x['gpu_focus']['texture'] for x in (before, w, after)]
                if not w['gpu_focus']['texture']['eligible_per_frame']:
                    warnings.append('Opaque texture bypass not exercised')
                if len({(t['eligible_per_frame'], t['triangles_per_frame']) for t in textures}) != 1:
                    warnings.append('Opaque texture workload changed')
            for group in GPU_GROUPS:
                records = [x['gpu_focus']['groups'][group] for x in (before, w, after)]
                if len({r['calls_per_frame'] for r in records}) != 1 or any(r['min_calls'] != r['max_calls'] for r in records):
                    warnings.append('Live effect draw counts changed: ' + group)
            if w['mask'] in [512 << i for i in range(6)]:
                group = GPU_GROUPS[(w['mask'] // 512).bit_length() - 1]
                records = [x['gpu_focus']['groups'][group] for x in (before, w, after)]
                if not any(r['bytes_per_frame'] for r in records):
                    warnings.append('Target pass not exercised: ' + group)
                elif not any(r['calls_per_frame'] for r in records):
                    warnings.append('No observed target draw calls; command bytes may be state only or SDK work: ' + group)
        cpu_savings={k:(before['cpu_ms'][k]+after['cpu_ms'][k])/2-v for k,v in w.get('cpu_ms',{}).items()}
        comparisons.append({'saved_cpu_ms':cpu_savings,'name':w['name'],'round':w['round'],'window':index,'baseline_windows':[index-1,index+1],
            'saved_ms':savings,'baseline_change_ms':baseline_change,'player_drift_across_comparison':drift,
            'camera_angle_drift_across_comparison':camera,'warnings':warnings})
    extra=[]
    if submission and not hypotheses and not gpu_focus and not rivals:
        for round_id in (0,1):
            pair={c['name']:c for c in comparisons if c['round']==round_id}
            if 'CITY' in pair and 'CITY_SUBMISSION_BYPASS' in pair:
                pixel,bypass=pair['CITY'],pair['CITY_SUBMISSION_BYPASS']
                extra.append({'round':round_id,'pixel_window':pixel['window'],'bypass_window':bypass['window'],
                    'additional_savings_ms':{k:v-pixel['saved_ms'][k] for k,v in bypass['saved_ms'].items() if k in pixel['saved_ms']},
                    'additional_cpu_savings_ms':{k:v-pixel['saved_cpu_ms'][k] for k,v in bypass['saved_cpu_ms'].items()},
                    'warnings':list(dict.fromkeys(pixel['warnings']+bypass['warnings']))})
    hypothesis_results=[]
    if hypotheses:
        for c in comparisons:
            w=windows[c['window']]
            hypothesis_results.append({'name':w['name'],'round':w['round'],'window':w['index'],
                **w['hypothesis'],
                'instrumentation_delta_ms':{k:-v for k,v in c['saved_ms'].items()},
                'instrumentation_cpu_delta_ms':{k:-v for k,v in c['saved_cpu_ms'].items()},
                'warnings':c['warnings']})
    return {'traffic_test':traffic,'rival_test':rivals,'gpu_focus':gpu_focus,'hypothesis_timing':hypotheses,'hypothesis_results':hypothesis_results,'city_submission_comparison':submission and not hypotheses and not gpu_focus and not rivals,'additional_bypass_savings':extra,'build':header['build'],'complete':complete,'reason':header['reason'],'health':rows.get('HEALTH',[{}])[0],
            'windows':list(windows.values()),'comparisons':comparisons,
            'notes':(['All city rendering and geometry remain enabled. Timed windows measure exclusive CPU wall-time scopes, not performance savings or pure CPU cycles.',
                      'Geometry includes classification, clipping and output construction; index assembly is separate. Material/submission includes cached combined packets.',
                      'instrumentation_delta_ms is timed window minus adjacent timers-off baselines; positive means timing windows were slower. Live scene variance is included.',
                      'Calibration is context only; do not subtract it as an exact correction. Compare both repeats before ranking targets.'] if hypotheses else []) + (['Opaque material binding adapter is active in matched sweep windows, including baselines; mode 32768 measures its overhead using the normal cached-material path. Cached geometry is retained. Baselines are diagnostic rendering, not an overhead-free release.',
                      'Texture-off changes only qualified opaque city texture enables; alpha/water/untextured paths and depth/geometry/order remain. Effects masks retain geometry but change depth/overdraw.',
                      'GPU group calls count ge_submit wrappers; command bytes also include other SDK work. Empty passes are not evidence of cheap visible effects.'] if gpu_focus else []) + [('Traffic render bypass skips CPU pose/bounds/material/geometry work and GPU submissions. Moving traffic simulation, collisions, occlusion proxies and ME paths continue. Parked vehicles remain visible.' if traffic else 'Rival AI, pose preparation and ME packets remain live. Only encounter skater bodies (mode 1, kinds 18-20) are targeted; effects/player/native pedestrians remain. CPU fallback PRIMs have zero count but keep bone/material work, and are flagged.' if rivals else 'Simulation, catch-up, ME paths, city preparation and actor occlusion remain enabled; bypass skips city material/geometry submission.' if submission and not hypotheses and not gpu_focus else
                      'Simulation, catch-up policy, ME preparation and GE vertex work remain enabled.'),
                     *(['Additional bypass savings include CPU submission, GE geometry and contention effects; they are not an isolated GPU vertex cost.'] if extra else []),
                     ('Traffic savings combine CPU preparation, GPU geometry/raster work and contention effects. Removing vehicle depth writes can increase later overdraw; this is not an isolated GPU cost.' if traffic else 'Rival packet removal also removes its depth writes and can change later overdraw.' if rivals else 'Hypothesis timing retains depth writes and draw ordering.' if hypotheses else 'Masks remove almost all raster work, including depth writes; later categories may gain overdraw.'),
                     'GE list lifetime includes CPU feed stalls and callback dispatch delay; it is not GPU busy time.',
                     'Positive saved_ms means less time than the average of adjacent normal-render windows.',
                     'Live actors move. Compare both rounds, camera drift, workload counts and per-tick costs.',
                     'Flat FPS can conceal millisecond savings because presentation remains VBlank paced.']}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report',type=Path);parser.add_argument('--out',type=Path)
    args=parser.parse_args();result=json.dumps(analyze(args.report),indent=2)+'\n'
    if args.out:args.out.write_text(result)
    else:print(result,end='')

if __name__=='__main__':main()
