#!/usr/bin/env python3
"""Review locally bracketed live PSP rendering trials; never infer additive wins."""
import argparse
import json
import math
from pathlib import Path
from statistics import mean, stdev

LOD_TRIAL_MODES = (
    ('normal', 'baseline'),
    ('sign_authored_LOD_50pct', 'candidate'),
    ('city_authored_LOD_50pct', 'candidate'),
    ('sign_city_authored_LOD_50pct', 'candidate'),
    ('city_mip_bias_plus_one', 'candidate'),
    ('hide_grind_signs', 'ceiling'),
    ('hide_city_far', 'ceiling'),
)
VIEW_TRIAL_MODES = (
    ('normal', 'baseline'),
    ('sky_after_opaque_city', 'candidate'),
    ('city_authored_LOD_50pct', 'candidate'),
    ('sign_authored_LOD_50pct', 'candidate'),
    ('sign_city_authored_LOD_50pct', 'candidate'),
    ('freeze_sign_pose_and_UV', 'isolation'),
    ('hide_sign_placements_21_22_29', 'ceiling'),
    ('world_viewport_75pct', 'isolation'),
    ('hide_sky_draw_keep_prep', 'ceiling'),
    ('hide_city_far', 'ceiling'),
)
ME_TRIAL_MODES = (
    ('ME_signs_lifts_lights', 'baseline'),
    ('ordinary_signs_lifts_lights', 'reference'),
    ('ME_signs_only', 'comparison'),
    ('ME_lifts_only', 'comparison'),
    ('ME_lights_only', 'comparison'),
)
ME_CADENCE_MODES = (('ME_every_3_frames', 'baseline'), ('ME_every_frame', 'reference'))
ME_MIXED_MODES = (('ME_lift1_sign3_light4', 'baseline'), ('ME_every_frame', 'reference'))
ME_MIXED_INTERVALS = {'sign': 3, 'lift': 1, 'light': 4}
ME_TARGETS = (('sign', 'lift', 'light'), (), ('sign',), ('lift',), ('light',))
ME_COUNTERS = {'bytes', 'queued', 'ready', 'late_passes', 'failed', 'used_sign_passes', 'used_lift_passes',
               'cpu_sign_passes', 'cpu_lift_passes', 'chunks', 'ticks', 'declined_placements', 'reuse_hits',
               'reuse_vertices', 'used_light_groups', 'cpu_light_groups', 'held_sign_passes', 'held_lift_passes',
               'held_light_groups', 'cold_sign_passes', 'cold_lift_passes', 'cold_light_views', 'lifetime_max_chunk_ticks'}
ME_FAMILY_COUNTERS = {f'queued_{family}_jobs' for family in ME_MIXED_INTERVALS}
ME_LIFT_COUNTERS = {'comparable_lift_draws', 'repeated_lift_draws'}


def target_counter(prefix, target):
    unit = 'passes' if target != 'light' else 'views' if prefix == 'cold' else 'groups'
    return f'{prefix}_{target}_{unit}'


def fresh_me_output(metrics, target):
    used = metrics['renderer_'+target_counter('used', target)+'_per_frame']
    held = metrics['renderer_'+target_counter('held', target)+'_per_frame']
    return used > held


def check_cadence(before, control, after, hardware, mixed):
    # A completed packet can already be a frame old at its first draw.
    # Count submissions and completions independently of its display stamp.
    windows = (before, control, after)
    targets = ME_TARGETS[0]
    visible = [[t for t in targets if m['renderer_'+target_counter('used', t)+'_per_frame']]
               for m in windows]
    if mixed:
        # Each block measures 24 frames after warmup, a whole number of
        # refresh cycles for all three independent producers.
        throttled = any(ME_MIXED_INTERVALS[t] > 1 for t in visible[1]) and all(
            w[f'renderer_queued_{t}_jobs_per_frame'] == (1 if i == 1 else 1/ME_MIXED_INTERVALS[t])
            for i, w in enumerate(windows) for t in visible[1])
    else:
        queues = [m['renderer_queued_per_frame'] for m in windows]
        # The older three-frame capture uses a joint sign and lift packet.
        throttled = 0 < queues[0] <= 2/3 and 0 < queues[2] <= 2/3 and max(queues[0], queues[2]) < queues[1] <= 2
    covered = all(m['renderer_ready_per_frame'] > 0 and
                  not any(m['renderer_'+key+'_per_frame'] for key in
                          ['failed', 'declined_placements'] + [target_counter('cold', t) for t in targets])
                  for m in windows)
    scheduled = hardware and throttled and bool(visible[1]) and visible[0] == visible[1] == visible[2]
    return visible[1], scheduled if mixed else scheduled and covered, covered


def fields(line):
    return dict(token.split('=', 1) for token in line.split()[1:] if '=' in token)


def me_metrics(block, legend, targets, samples, hardware):
    values = [int(v) for v in block.get('grind_render', '').split(',')]
    if len(values) != len(legend) or any(v < 0 for v in values):
        raise ValueError('Invalid Grind renderer counters')
    counts = dict(zip(legend, values))
    if ME_FAMILY_COUNTERS.issubset(counts) and sum(counts[k] for k in ME_FAMILY_COUNTERS) != counts['queued']:
        raise ValueError('Family job counts do not match total ME submissions')
    if ME_LIFT_COUNTERS.issubset(counts):
        if not 0 <= counts['repeated_lift_draws'] <= counts['comparable_lift_draws'] <= min(2*samples, counts['used_lift_passes']):
            raise ValueError('Invalid consecutive elevator packet counts')
    if counts['reuse_hits'] or counts['reuse_vertices'] or (not targets and counts['queued']):
        raise ValueError('Renderer activity outside the selected ME trial')
    for target in ME_TARGETS[0]:
        used, held, cold, cpu = (counts[target_counter(prefix, target)] for prefix in ('used', 'held', 'cold', 'cpu'))
        queued = counts.get(f'queued_{target}_jobs', 0)
        if held > used or queued > samples or (hardware and target in targets and cpu) or (target not in targets and (used or cold or queued)):
            raise ValueError(f'Unexpected {target} drawing policy during ME trial')
    metrics = {}
    for name, value in counts.items():
        gauge = name in ('bytes', 'lifetime_max_chunk_ticks')
        key = 'renderer_'+name+('' if gauge else '_per_frame')
        metrics[key] = value if gauge else value/samples
    return metrics


def analyze(text):
    lines = text.splitlines()
    if not lines or not lines[0].startswith('JGR_SAVINGS '):
        raise ValueError('Not a savings capture')
    header = fields(lines[0])
    lod_trials = header.get('version') == '4' and header.get('profile') == 'grind_lod_trials' and header.get('stage') == '6'
    view_trials = header.get('version') == '5' and header.get('profile') == 'grind_view_trials' and header.get('stage') == '6'
    me_trials = (header.get('version') == '5' and header.get('profile') in ('grind_me_trials', 'grind_me_cadence', 'grind_me_mixed_cadence')
                 and header.get('stage') == '6')
    mixed = me_trials and header['profile'] == 'grind_me_mixed_cadence'
    cadence = mixed or (me_trials and header['profile'] == 'grind_me_cadence')
    camera_trials = view_trials or me_trials
    focus = lod_trials or camera_trials or (header.get('version') == '3' and header.get('profile') in ('grind_focus', 'grind_hotspots') and header.get('stage') == '6')
    grind = focus or (header.get('version') == '2' and header.get('profile') == 'grind_components' and header.get('stage') == '6')
    if not grind and not (header.get('version') == '1' and header.get('stage') == '2'):
        raise ValueError('Unsupported savings profile/version/stage')
    records = {}
    for line in lines[1:]:
        if not line.strip():
            continue
        records.setdefault(line.split()[0], []).append(fields(line))
    method, layout, end = (records[k][0] for k in ('METHOD', 'LAYOUT', 'END'))
    if end['complete'] != '1' or end['error'] != '0':
        raise ValueError('Capture incomplete or interrupted; inspect raw partial rows')
    modes = {int(r['id']): r for r in records['MODE']}
    n = len(modes)-1
    if set(modes) != set(range(n+1)) or int(method['blocks']) != 4*n+1:
        raise ValueError('Invalid mode table')
    if lod_trials or camera_trials:
        table = ME_TRIAL_MODES if me_trials else VIEW_TRIAL_MODES if view_trials else LOD_TRIAL_MODES
        if cadence:
            table = ME_MIXED_MODES if mixed else ME_CADENCE_MODES
        expected = dict(enumerate(table))
        actual = {i: (r.get('name'), r.get('kind')) for i, r in modes.items()}
        if actual != expected or len(records['MODE']) != len(expected):
            raise ValueError('Grind Square trial names or comparison types changed')
        rule_name = 'ME_TRIAL_RULES' if me_trials else 'VIEW_TRIAL_RULES' if view_trials else 'LOD_TRIAL_RULES'
        rules = records.get(rule_name, [])
        required = {} if me_trials else dict(candidate_requires_renderable_far='1', sign_distance_scale='0.5', city_distance_scale='0.5')
        if camera_trials:
            required.update(pan_phase_per_block='1', anchor_eye='1', phase_matrix_check='1')
            span = float(rules[0].get('pan_clip_span', 'nan')) if rules else 0
            if not math.isfinite(span) or span < .0001:
                raise ValueError('Camera pan did not run')
        if me_trials:
            required.update(unchanged_visibility='1', reuse='0')
            legend = rules[0].get('renderer_counters', '').split(',')
            valid_legends = [ME_COUNTERS | ME_FAMILY_COUNTERS | ME_LIFT_COUNTERS]
            if not mixed:
                valid_legends.append(ME_COUNTERS)
            if len(legend) != len(set(legend)) or set(legend) not in valid_legends:
                raise ValueError('Unsupported Grind renderer counter legend')
            if mixed:
                settings, = records.get('ME_CADENCE', [])
                intervals = {k: int(settings[f'{k}_frames']) for k in ME_MIXED_INTERVALS}
                margin = float(settings['retained_xy_scale'])
                if intervals != ME_MIXED_INTERVALS or settings['reference_frames'] != '1' or not math.isfinite(margin) or margin < 1:
                    raise ValueError('Invalid Grind ME refresh intervals or retained view scale')
            health = records.get('HEALTH', [])
            if len(health) != 1 or any(health[0].get(k) not in ('0', '1') for k in ('available', 'audio', 'pedestrian_ME')):
                raise ValueError('Missing or invalid ME health controls')
            view = records.get('VIEW', [])
            if len(view) != 1 or 'zone' not in view[0]:
                raise ValueError('Missing camera anchor')
            for key, size in (('player', 3), ('eye', 3), ('clip', 16)):
                vector = [float(v) for v in view[0].get(key, '').split(',')]
                if len(vector) != size or not all(map(math.isfinite, vector)):
                    raise ValueError('Invalid camera anchor')
        elif view_trials:
            required.update(actual_late_sky_count='1', viewport_quarters='3', viewport_upscale='0',
                            freeze_sign_pose_and_UV='1', group_placements='21,22,29')
        else:
            required.update(world_resolution_quarters='4', HUD_native='1', default_gameplay_unchanged='1', squared_threshold_scale='0.25',
                        sign_only_keeps_city_LOD='1', city_only_keeps_sign_LOD='1',
                        generic_scenery_LOD_unchanged='1', combined_measured_separately='1',
                        mip_bias_offset='1', mip_bias_preserves_geometry='1', mip_bias_restored='1',
                        removal_modes_are_ceilings='1', visual_review_required='1', moving_playtest_required='1')
        if len(rules) != 1 or any(rules[0].get(k) != v for k, v in required.items()):
            raise ValueError('Missing or incompatible Grind trial controls')
        limits = records.get('LIMITS', [])
        if len(limits) != 1 or any(limits[0].get(k) != v for k, v in
                dict(lod_uses_existing_pairs='1', empty_far_models_may_disappear='0',
                     no_building_LOD_generated='1', no_additive_savings_assumption='1').items()):
            raise ValueError('Grind LOD candidate geometry contract changed')
        if any(method.get(k) != v for k, v in dict(warmup='12', samples='24', live_simulation='1',
                ME_scheduler_unchanged='1', reverse_repeat='1', bracketed_baseline='1', io_after_test='1').items()):
            raise ValueError('Grind LOD trial method changed')
    blocks = records.get('BLOCK', [])
    if len(blocks) != 4*n+1 or int(end['completed_blocks']) != len(blocks):
        raise ValueError('Missing blocks')
    samples = int(method['samples'])
    keys = {'cpu_us': 'cpu', 'player_us': 'player', 'player_detail_us': 'player_detail',
            'render_us': 'render', 'props_us': 'props', 'city_work': 'city_work'}
    # This version records these established FPS enum layouts. Refuse to
    # attribute columns after a future source change without updating here.
    if int(layout['cpu']) != 22 or int(layout['player']) != 8 or int(layout['props']) not in ((12,) if grind else (9,12)):
        raise ValueError('Unsupported phase layout')
    for i, b in enumerate(blocks):
        expected = 0 if i % 2 == 0 else i//2+1 if i//2 < n else 2*n-i//2
        if int(b['index']) != i or int(b['mode']) != expected or int(b['frames']) != samples:
            raise ValueError('Incorrect order or unbalanced samples')
        if not 0 <= float(b['eye_drift2']) <= (.000001 if camera_trials else 16) or not 0 <= float(b['clip_drift']) <= (.00025 if camera_trials else .02):
            raise ValueError('Camera changed')
        for key, dimension in keys.items():
            b[key] = [int(v) for v in b[key].split(',')]
            if len(b[key]) != int(layout[dimension]) or any(v < 0 for v in b[key]):
                raise ValueError('Invalid phase vector')
        for key in ('cpu_samples_us', 'elapsed_samples_us'):
            b[key] = [int(v) for v in b[key].split(',')]
            if len(b[key]) != samples or any(v <= 0 for v in b[key]):
                raise ValueError('Missing per-frame samples')
        if sum(b['cpu_samples_us']) != sum(b['cpu_us']) or sum(b['elapsed_samples_us']) != int(b['elapsed_us']):
            raise ValueError('Sample totals disagree')
        if sum(b['player_us']) > b['cpu_us'][1]+samples or sum(b['props_us']) > b['cpu_us'][10]+samples:
            raise ValueError('Nested phases exceed parent')
        cpu = sum(b['cpu_us'])/(1000*samples)
        b['metrics'] = {
            'cpu_ms': cpu, 'fps': samples*1e6/int(b['elapsed_us']),
            'elapsed_ms': int(b['elapsed_us'])/(1000*samples),
            'ge_wait_ms': int(b['ge_us'])/(1000*samples),
            'vblank_ms': int(b['vblank_us'])/(1000*samples),
            'ticks_per_frame': int(b['ticks'])/samples,
            'player_ms': b['cpu_us'][1]/(1000*samples),
            'player_ms_per_tick': b['cpu_us'][1]/(1000*max(1, int(b['ticks']))),
            'city_ms': (b['cpu_us'][9]+b['cpu_us'][15])/(1000*samples),
            'props_ms': b['cpu_us'][10]/(1000*samples),
            'actors_and_ped_ms': sum(b['cpu_us'][j] for j in (11,16,17,18,19,20,21))/(1000*samples),
            'effects_ms': b['cpu_us'][12]/(1000*samples),
            'wall_graffiti_ms': b['cpu_us'][14]/(1000*samples),
            'city_triangles': int(b['city_triangles'])/samples,
            'pedestrians': int(b['peds'])/samples,
            'observer_ms': int(b['observer_us'])/(1000*samples),
            'fallbacks': int(b['fallbacks']),
        }
        if grind:
            geometry = [int(v) for v in b['geometry'].split(',')]
            if len(geometry) != 7 or any(v < 0 for v in geometry):
                raise ValueError('Invalid geometry vector')
            if int(b['city_frames']) or int(b['city_clock_reads']):
                raise ValueError('Grind profile unexpectedly enabled detailed city timing')
            b['metrics'].update({
                'signs_ms': b['props_us'][11]/(1000*samples),
                'lifts_ms': b['props_us'][10]/(1000*samples),
                'light_strips_ms': b['props_us'][9]/(1000*samples),
                # This legacy phase wraps level_shadows_prepare/world as well
                # as traffic_draw_world; it cannot isolate moving traffic.
                'traffic_and_shadow_ms': b['props_us'][2]/(1000*samples),
                'sign_triangles': int(b['sign_triangles'])/samples,
                'sky_triangles': geometry[0]/samples,
                'city_near_triangles': geometry[1]/samples,
                'city_far_triangles': geometry[2]/samples,
                'lift_triangles': sum(geometry[4:6])/samples,
                'light_triangles': geometry[6]/samples,
                'detailed_render_samples': int(b['house_frames']),
            })
        if focus:
            for key, names, divisor in (
                ('focus_us', ('graph_ms','group_parent_ms','group_AI_ms','attached_ms','sign_queue_ms','sign_import_ms'), 1000*samples),
                ('focus_work', ('ME_queued','ME_imported','ME_late','ME_busy','ME_unavailable','ME_vertices','CPU_vertices','CPU_bones'), samples)):
                vector = [int(v) for v in b[key].split(',')]
                if len(vector) != len(names) or any(v < 0 for v in vector):
                    raise ValueError('Invalid focus vector')
                b['metrics'].update({name: value/divisor for name, value in zip(names, vector)})
        if camera_trials:
            late_frames = int(b['late_sky_frames'])
            if not 0 <= late_frames <= samples or (modes[expected]['name'] != 'sky_after_opaque_city' and late_frames):
                raise ValueError('Late sky counted outside its trial')
            b['metrics']['late_sky_pct'] = 100*late_frames/samples
            b['metrics']['frames_within_34ms_pct'] = 100*sum(t <= 34000 for t in b['elapsed_samples_us'])/samples
        if me_trials:
            targets = ME_TARGETS[0 if cadence else expected]
            b['metrics'].update(me_metrics(b, legend, targets, samples, health[0]['available'] == '1'))
    normal = [b['metrics'] for b in blocks[::2]]
    baseline = {k: mean(b[k] for b in normal) for k in normal[0]}
    baseline['fps'] = 1000/baseline['elapsed_ms']
    rows = []
    for mode in range(1, n+1):
        trials = []
        for i in (2*mode-1, 4*n-2*mode+1):
            a, b, c = blocks[i-1:i+2]
            reference = {k: .5*(a['metrics'][k]+c['metrics'][k]) for k in baseline}
            reference['fps'] = 1000/reference['elapsed_ms']
            delta = {k: reference[k]-b['metrics'][k] for k in baseline}
            drift = abs(a['metrics']['cpu_ms']-c['metrics']['cpu_ms'])
            # Descriptive noise indicator only: frames are correlated, so
            # this is deliberately not labeled a statistical confidence CI.
            spread = max(stdev(r['cpu_samples_us'])/1000 for r in (a,b,c))
            trials.append({'block': i, 'baseline': reference, 'test': b['metrics'],
                           'saved': delta, 'baseline_drift_ms': drift,
                           'frame_spread_ms': spread,
                           'elapsed_drift_ms': abs(a['metrics']['elapsed_ms']-c['metrics']['elapsed_ms']),
                           'elapsed_spread_ms': max(stdev(r['elapsed_samples_us'])/1000 for r in (a,b,c)),
                           'ge_drift_ms': abs(a['metrics']['ge_wait_ms']-c['metrics']['ge_wait_ms'])})
        savings = [t['saved']['cpu_ms'] for t in trials]
        noise = max(.25, *(t['baseline_drift_ms'] for t in trials),
                    *(t['frame_spread_ms']/math.sqrt(samples) for t in trials))
        stable = min(savings) > noise and abs(savings[0]-savings[1]) <= max(1., .5*abs(mean(savings)))
        fallback_noise = any(t['test']['fallbacks'] or t['baseline']['fallbacks'] for t in trials)
        if fallback_noise:
            stable = False
        frame_savings = [t['saved']['elapsed_ms'] for t in trials]
        frame_noise = max(.25, *(t['elapsed_drift_ms'] for t in trials),
                          *(t['elapsed_spread_ms']/math.sqrt(samples) for t in trials))
        frame_stable = min(frame_savings) > frame_noise and abs(frame_savings[0]-frame_savings[1]) <= max(1., .5*abs(mean(frame_savings)))
        ge_savings = [t['saved']['ge_wait_ms'] for t in trials]
        rows.append({'mode': mode, 'name': modes[mode]['name'], 'kind': modes[mode]['kind'],
                     'cpu_saved_ms': mean(savings), 'repeat_range_ms': [min(savings), max(savings)],
                     'noise_indicator_ms': noise,
                     'pedestrian_fallbacks_present': fallback_noise,
                     'elapsed_saved_ms': mean(t['saved']['elapsed_ms'] for t in trials),
                     'frame_repeat_range_ms': [min(frame_savings), max(frame_savings)],
                     'frame_noise_indicator_ms': frame_noise,
                     'frame_repeatable_signal': frame_stable,
                     'ge_wait_saved_ms': mean(ge_savings),
                     'ge_positive_in_both_repeats': min(ge_savings) > 0,
                     'positive_in_both_repeats': min(savings) > 0,
                     'repeatable_signal': stable, 'trials': trials})
        if view_trials and modes[mode]['name'] == 'sky_after_opaque_city':
            exercised = all(t['test']['late_sky_pct'] > 0 for t in trials)
            rows[-1]['late_sky_exercised_in_both_repeats'] = exercised
            if not exercised:
                rows[-1]['repeatable_signal'] = False
                rows[-1]['frame_repeatable_signal'] = False
        if me_trials:
            exercised = health[0]['available'] == '1'
            selected = ME_TARGETS[0 if cadence else mode]
            removed = set(ME_TARGETS[0]) - set(selected)
            for t in trials:
                i = t['block']
                if cadence:
                    visible, scheduled, covered = check_cadence(blocks[i-1]['metrics'], t['test'], blocks[i+1]['metrics'],
                                                               health[0]['available'] == '1', mixed)
                    t['visible_ME_families'], t['cadence_exercised'] = visible, scheduled
                    if mixed:
                        t['complete_geometry'] = covered
                    exercised &= t['cadence_exercised']
                    continue
                t['baseline_ME_used'] = [target for target in ME_TARGETS[0]
                    if all(fresh_me_output(blocks[j]['metrics'], target) for j in (i-1, i+1))]
                t['test_ME_used'] = [target for target in selected
                    if fresh_me_output(t['test'], target)]
                exercised &= (any(target in t['baseline_ME_used'] for target in removed) and
                              len(t['test_ME_used']) == len(selected))
            rows[-1]['ME_comparison_exercised_in_both_repeats'] = exercised
            comparable = exercised and all(t.get('complete_geometry', True) for t in trials)
            all_cpu = [-v for v in savings]
            all_frame = [-v for v in frame_savings]
            policy = 'mixed_cadence' if mixed else 'every_3_frames' if cadence else 'full_ME'
            rows[-1][policy+'_cpu_saved_ms'] = mean(all_cpu)
            rows[-1][policy+'_frame_saved_ms'] = mean(all_frame)
            rows[-1][policy+'_repeatable_cpu_gain'] = (comparable and not fallback_noise and min(all_cpu) > noise and
                abs(all_cpu[0]-all_cpu[1]) <= max(1., .5*abs(mean(all_cpu))))
            rows[-1][policy+'_repeatable_frame_gain'] = (comparable and min(all_frame) > frame_noise and
                abs(all_frame[0]-all_frame[1]) <= max(1., .5*abs(mean(all_frame))))
            if not comparable:
                rows[-1]['repeatable_signal'] = False
                rows[-1]['frame_repeatable_signal'] = False
    rows.sort(key=lambda r: (r['kind'] != 'candidate', -r['elapsed_saved_ms'], -r['cpu_saved_ms']))
    if mixed:
        policy_limits = (
            'Both modes repeat the same camera pan. The mixed schedule requests elevators every frame, '
            'signs every third frame and lights every fourth frame. The reference requests every family each frame. '
            'The capture counts actual submissions per family. Completed geometry can be retained on screen. '
            'Repeatable timing gains require both repeats to exercise the schedule with complete geometry. ')
    elif cadence:
        policy_limits = (
            'Every-third-frame and every-frame updates use the same camera pan and full ME renderer. '
            'Visible families and packet submissions are checked in each repeat. A queued packet covers signs and lifts together or lights. '
            'Displayed geometry can come from a previously completed packet in either mode. ')
    elif me_trials:
        policy_limits = (
            'The baseline requests ME rendering for signs, lifts and flashing lights. Negative time saved favors that baseline. '
            'Used counts include held packets. Fully held or cold comparisons cannot establish a repeatable offload gain. '
            'CPU counts cover ordinary draws in the explicit controls and on systems without an ME. Cold lights count views while used lights count groups. '
            'Late passes missed their first draw deadline. Ticks are raw ME counter units and peak chunk ticks span the stage lifetime. '
            'Check both repeats for actual ME use and compare elapsed frame time alongside CPU time. ')
    elif view_trials:
        policy_limits = (
            'The same camera pan repeats from the selected position in every block. Actors and signs continue on their own clocks. '
            'Late-sky percentage counts actual draws after opaque city. The three-sign removal measures only those placements from this view. '
            'The 75% viewport reduces each world dimension and retains native HUD rendering. Sign freeze holds visible poses and UV offsets. '
            'Compare time within 34 ms as well as average FPS. ')
    elif lod_trials:
        policy_limits = (
            'LOD candidates use renderable authored far geometry at half its normal switch distance; appearance must be reviewed. '
            'The separate mip candidate adds one to city texture bias while retaining geometry; texture sharpness must be reviewed. '
            'Removal modes are diagnostic ceilings, not proposed gameplay policies. World and HUD resolution stay native. '
            'The combined candidate is measured separately; its savings must not be inferred by addition. ')
    else:
        policy_limits = (
            'Focus viewport controls shrink the image without upscale and leave the 8888 framebuffer unchanged. '
            'The CPU-reference mode disables only prepared-sign ME jobs: negative savings favor ME. ')
    result = {'build': header['build'], 'profile': header.get('profile', 'kogane'), 'baseline': baseline,
            'cpu_reduction_to_33_33ms': max(0., baseline['cpu_ms']-1000/30),
            'limits': 'CPU wall-time target is a screening threshold, not a guarantee of 30 FPS. '
                      'Live actors evolve; inspect neighboring baselines and both repeats. Pedestrian CPU fallbacks flag a noisy capture. '
                      'Removal tests bound only the omitted visual work; simulation remains. '
                      'CPU and frame signals are independent; GE wait is residual queue drain, not total GPU time. '
                      + policy_limits +
                      'Do not add savings from separate modes. Stationary-view gains need a moving playtest.',
            'results': rows}
    if camera_trials:
        result['media_engine'] = records['HEALTH'][0]
        result['view'] = records['VIEW'][0]
    if mixed:
        result['refresh_intervals'] = intervals
        result['retained_xy_scale'] = margin
        result['lift_packet_continuity'] = {}
        for mode, group in [('mixed', blocks[::2]), ('every_frame', blocks[1::2])]:
            comparable = sum(round(b['metrics']['renderer_comparable_lift_draws_per_frame']*samples) for b in group)
            repeated = sum(round(b['metrics']['renderer_repeated_lift_draws_per_frame']*samples) for b in group)
            result['lift_packet_continuity'][mode] = {
                'comparable_draws': comparable, 'repeated_draws': repeated,
                'repeat_percent': 100*repeated/comparable if comparable else None}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--json', type=Path)
    args = parser.parse_args()
    result = analyze(args.capture.read_text())
    if args.json:
        args.json.write_text(json.dumps(result, indent=2)+'\n')
    b = result['baseline']
    print(f"Baseline: {b['fps']:.2f} FPS, {b['cpu_ms']:.2f} ms CPU, {b['ge_wait_ms']:.2f} ms GE wait; "
          f"{b['ticks_per_frame']:.2f} ticks/frame")
    print(f"CPU reduction to 33.33 ms: {result['cpu_reduction_to_33_33ms']:.2f} ms (not an FPS promise)")
    if result['profile'] in ('grind_me_cadence', 'grind_me_mixed_cadence'):
        row, = result['results']
        mixed = result['profile'] == 'grind_me_mixed_cadence'
        policy = 'mixed_cadence' if mixed else 'every_3_frames'
        if mixed:
            print('Elevators every frame, signs every third and lights every fourth. Positive savings favor this mixed schedule.')
        else:
            print('Every 3 frames compared to every frame (positive savings favor every 3 frames).')
        for t in row['trials']:
            b, test = t['baseline'], t['test']
            print(f"Block {t['block']}   FPS {b['fps']:.2f} / {test['fps']:.2f}   "
                  f"packets/frame {b['renderer_queued_per_frame']:.2f} / {test['renderer_queued_per_frame']:.2f}   "
                  f"visible {', '.join(t['visible_ME_families']) or 'none'}   exercised {t['cadence_exercised']}")
            if mixed:
                rates = [f"{k} {b[f'renderer_queued_{k}_jobs_per_frame']:.2f}/{test[f'renderer_queued_{k}_jobs_per_frame']:.2f}"
                         for k in ME_MIXED_INTERVALS]
                print('  Jobs/frame mixed/reference   '+'   '.join(rates)+f"   complete geometry {t['complete_geometry']}")
        print(f"CPU saved {row[policy+'_cpu_saved_ms']:.2f} ms   Frame saved {row[policy+'_frame_saved_ms']:.2f} ms   "
              f"Repeatable CPU / frame gain: {row[policy+'_repeatable_cpu_gain']} / {row[policy+'_repeatable_frame_gain']}")
        if mixed:
            for mode, counts in result['lift_packet_continuity'].items():
                percent = counts['repeat_percent']
                rate = f"{percent:.1f}%" if percent is not None else "unavailable"
                print(f"Consecutive visible elevator draws using the same packet ({mode})   "
                      f"{counts['repeated_draws']}/{counts['comparable_draws']}   {rate}")
    elif result['profile'] == 'grind_me_trials':
        if result['media_engine']['available'] == '0':
            print('Physical Media Engine unavailable. Every offload comparison is unexercised.')
        else:
            print('All three on the ME versus each control. Positive savings favor full offload.')
        print('Control                         CPU saved    Frame saved   Repeatable CPU / frame gain')
        for row in sorted(result['results'], key=lambda row: row['mode']):
            print(f"{row['name']:28} {row['full_ME_cpu_saved_ms']:8.2f} ms {row['full_ME_frame_saved_ms']:8.2f} ms   "
                  f"{'yes' if row['full_ME_repeatable_cpu_gain'] else 'no'} / {'yes' if row['full_ME_repeatable_frame_gain'] else 'no'}")
        print('Per-frame counts are ME used / held / cold / explicit CPU. Light cold counts are per view.')
        print('Mode                        FPS   CPU ms         Sign passes         Lift passes        Light groups    Late  Chunks   ME ticks  Exercised')
        def print_me(name, metrics, exercised):
            m = lambda key: metrics['renderer_'+key+'_per_frame']
            targets = ['/'.join(f"{m(target_counter(prefix, target)):.1f}" for prefix in ('used', 'held', 'cold', 'cpu'))
                       for target in ME_TARGETS[0]]
            print(f"{name:24} {metrics['fps']:6.2f} {metrics['cpu_ms']:8.2f} "
                  f"{' '.join(f'{result:>19}' for result in targets)} "
                  f"{m('late_passes'):7.1f} {m('chunks'):7.1f} {m('ticks'):10.0f}  {exercised}")
        print_me(ME_TRIAL_MODES[0][0], b, 'baseline')
        for row in sorted(result['results'], key=lambda row: row['mode']):
            metrics = {k: mean(t['test'][k] for t in row['trials']) for k in b}
            metrics['fps'] = 1000/metrics['elapsed_ms']
            print_me(row['name'], metrics, 'yes' if row['ME_comparison_exercised_in_both_repeats'] else 'no')
    else:
        print('Kind       Test                                CPU saved   Frame saved    GE wait saved  CPU / frame signal')
        for r in result['results']:
            print(f"{r['kind']:10} {r['name']:35} {r['cpu_saved_ms']:7.2f} ms {r['elapsed_saved_ms']:7.2f} ms {r['ge_wait_saved_ms']:7.2f} ms  "
                  f"{'yes' if r['repeatable_signal'] else 'no'} / {'yes' if r['frame_repeatable_signal'] else 'no'}")
    print(result['limits'])


if __name__ == '__main__':
    main()
