#!/usr/bin/env python3
"""Compare whole-frame timing from a PSP publication or workload sweep."""
import argparse
import json
from pathlib import Path

ORDER = (0, 1, 2, 2, 1, 0)
NAMES = ('streamed', 'whole_city', 'chunks64')
WORK_ORDER = (0,1,2,3,4,5,6,6,5,4,3,2,1,0)
PLAN_ORDER = (0,7,8,8,7,0)
MATERIAL_ORDER = (8,9,10,10,9,8)
RESOLUTION_ORDER = (10,11,12,12,11,10)
CHAIN_ORDER = (10,13,13,10,14)
PARTIAL_ORDER = (10,15,15,10,14)
PARTIAL_NORMAL_ORDER = (16,10,15,15,10,16)
STATIC_PROP_ORDER = (16,18,17,17,18,16)
MATERIAL_CLIP_ORDER = (16,19,20,20,19,16)
PROP_BOUNDS_ORDER = (16,21,22,22,21,16)
VEHICLE_NEAR_ORDER = (16,23,24,24,23,16)
ARROW_EARLY_ORDER = (16,25,26,26,25,16)
ARROW_CENTER_ORDER = (16,27,28,28,27,16)
ARROW_COMPARE_ORDER = (16,25,26,28,29,29,28,26,25,16)
CITY_PREP_ORDER = (16,30,31,31,30,16)
CITY_REPLAY_ORDER = (16,32,33,33,32,16)
WORK_NAMES = ('baseline','player_strips','city_direct','no_player','no_city','strips_direct','timers','city_plan','plan_strips','small_palette','material_order','world_360x204','world_240x136','city_chains','city_hotspots','partial_plans','normal_settings','retained_props','copying_props','clip_reference','classified_clip','bounds_reference','early_prop_bounds','contact_reference','early_vehicle_range','arrow_reference','early_arrow_bounds','billboard_reference','exact_center_cache','early_and_cache','full_preparation','exact_preparation_reuse','ordinary_city_draw','retained_city_commands')
CITY_PHASES = ('setup','source','frustum','occlusion','traversal','material','geometry','indices','submission','instance')


def fields(line):
    return dict(part.split('=', 1) for part in line.split()[1:] if '=' in part)


def analyze(text):
    lines = text.splitlines()
    city_replay = any(s.startswith('JGR_CITY_REPLAY ') for s in lines)
    city_prep = city_replay or any(s.startswith('JGR_CITY_PREP ') for s in lines)
    arrow_compare = any(s.startswith('JGR_ARROW_COMPARE ') for s in lines)
    arrow_center = any(s.startswith('JGR_ARROW_CENTER ') for s in lines)
    arrow_early = any(s.startswith('JGR_ARROW_EARLY ') for s in lines)
    vehicle_near = any(s.startswith('JGR_VEHICLE_NEAR ') for s in lines)
    prop_bounds = any(s.startswith('JGR_PROP_BOUNDS ') for s in lines)
    material_clip = any(s.startswith('JGR_MATERIAL_CLIP ') for s in lines)
    static_props = any(s.startswith('JGR_STATIC_PROPS ') for s in lines)
    city_partial = city_prep or arrow_compare or arrow_center or arrow_early or vehicle_near or prop_bounds or material_clip or static_props or any(s.startswith('JGR_CITY_PARTIAL ') for s in lines)
    city_chain = city_partial or any(s.startswith('JGR_CITY_CHAIN ') for s in lines)
    resolution = any(s.startswith('JGR_WORLD_RESOLUTION ') for s in lines)
    city_material = any(s.startswith('JGR_CITY_MATERIAL ') for s in lines)
    city_mesh = any(s.startswith('JGR_CITY_MESH ') for s in lines)
    city_plan = city_chain or resolution or city_material or city_mesh or any(s.startswith('JGR_CITY_PLAN ') for s in lines)
    workload = city_plan or any(s.startswith('JGR_WORKLOAD ') for s in lines)
    order, names = (PARTIAL_ORDER if city_partial else CHAIN_ORDER if city_chain else RESOLUTION_ORDER if resolution else MATERIAL_ORDER if city_material else PLAN_ORDER if city_plan else WORK_ORDER, WORK_NAMES) if workload else (ORDER, NAMES)
    prefix = 'JGR_CITY_REPLAY ' if city_replay else 'JGR_CITY_PREP ' if city_prep else 'JGR_ARROW_COMPARE ' if arrow_compare else 'JGR_ARROW_CENTER ' if arrow_center else 'JGR_ARROW_EARLY ' if arrow_early else 'JGR_VEHICLE_NEAR ' if vehicle_near else 'JGR_PROP_BOUNDS ' if prop_bounds else 'JGR_MATERIAL_CLIP ' if material_clip else 'JGR_STATIC_PROPS ' if static_props else 'JGR_CITY_PARTIAL ' if city_partial else 'JGR_CITY_CHAIN ' if city_chain else 'JGR_WORLD_RESOLUTION ' if resolution else 'JGR_CITY_MATERIAL ' if city_material else 'JGR_CITY_MESH ' if city_mesh else 'JGR_CITY_PLAN ' if city_plan else 'JGR_WORKLOAD ' if workload else 'JGR_GE_SCHEDULE '
    if city_prep:
        names = tuple(('normal_replay' if city_replay else 'normal_reuse') if i==16 else n for i,n in enumerate(names))
    if arrow_compare:
        names = tuple({16:'normal_both',26:'early_only',28:'cache_only'}.get(i,n) for i,n in enumerate(names))
    if city_mesh:
        names = tuple({0:'mesh_base',7:'mesh_plan',8:'mesh_plan_strips'}.get(i,n) for i,n in enumerate(names))
    if city_material:
        names = tuple('material_reference' if i==8 else n for i,n in enumerate(names))
    if city_chain:
        names = tuple('native_reference' if i==10 else n for i,n in enumerate(names))
    if resolution:
        names = tuple('native_480x272' if i==10 else n for i,n in enumerate(names))
    header = next((fields(s) for s in lines if s.startswith(prefix)), None)
    end = next((fields(s) for s in lines if s.startswith('END ')), None)
    partial_normal = bool(city_prep or arrow_compare or arrow_center or arrow_early or vehicle_near or prop_bounds or material_clip or static_props or (city_partial and header and header.get('version') == '2'))
    if partial_normal: order = CITY_REPLAY_ORDER if city_replay else CITY_PREP_ORDER if city_prep else ARROW_COMPARE_ORDER if arrow_compare else ARROW_CENTER_ORDER if arrow_center else ARROW_EARLY_ORDER if arrow_early else VEHICLE_NEAR_ORDER if vehicle_near else PROP_BOUNDS_ORDER if prop_bounds else MATERIAL_CLIP_ORDER if material_clip else STATIC_PROP_ORDER if static_props else PARTIAL_NORMAL_ORDER
    if not header or (header.get('version') != '1' and not (city_partial and not (city_prep or arrow_compare or arrow_center or arrow_early or vehicle_near or prop_bounds or material_clip or static_props) and header.get('version') == '2')) or not end:
        raise ValueError('Missing or unsupported capture header/footer')
    if end.get('complete') != '1' or end.get('error') != '0' or end.get('blocks') != str(len(order)):
        raise ValueError('Incomplete/cancelled capture: '+str(end))
    blocks = [fields(s) for s in lines if s.startswith('BLOCK ')]
    if len(blocks) != len(order):
        raise ValueError(f'Expected {len(order)} balanced blocks')
    samples = []
    for index, b in enumerate(blocks):
        n = int(b['frames'])
        if int(b['index']) != index or int(b['mode']) != order[index] or n != 60:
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
        samples.append(dict(index=index, mode=order[index], name=names[order[index]], frames=n,
            elapsed_us=elapsed, fps=1e6*n/elapsed, frame_ms=ms(elapsed), ready_ms=ms(elapsed-blank),
            cpu_ms=ms(sum(c)), city_ms=ms(c[9]+c[15]), city_prepare_ms=ms(c[15]), city_draw_ms=ms(c[9]),
            city_phases_ms=dict(zip(CITY_PHASES,(ms(v) for v in r[7:]))), geometry_ms=ms(r[13]),
            noncity_ms=ms(sum(c)-c[9]-c[15]), player_ms=ms(c[1]),
            player_per_tick_ms=c[1]/(1000*ticks) if ticks else None, ticks_per_frame=ticks/n,
            logic_ms=ms(sum(c[:7])), draw_ms=ms(sum(c[7:])), props_ms=ms(c[10]),
            characters_ms=ms(c[11]+c[20]), effects_ms=ms(c[12]), hud_ms=ms(c[13]),
            effect_phases_ms=dict(zip(('pickups','player_fx','rival_mist','bubble','world_arrows','attached_arrows','attached_paint'),(ms(v) for v in r[:7]))),
            ge_wait_ms=ms(ge), vblank_ms=ms(blank), observer_ms=ms(int(b['observer_us'])),
            publications_per_frame=int(b['publications'])/n, pedestrians_per_frame=int(b['pedestrians'])/n,
            gpu_start_busy_frames=int(b['gpu_start_busy']), gpu_end_busy_frames=int(b['gpu_end_busy']),
            gpu_start_stalled_frames=int(b['gpu_start_stalled']), gpu_end_stalled_frames=int(b['gpu_end_stalled']),
            gpu_missing_frames=int(b['gpu_missing']), eye=b['eye'], forward=b['forward'],
            clip_bits=b['clip_bits'], city_work_per_frame=[v/n for v in vectors['city_work']]))
        if workload:
            mesh = [int(v) for v in b['mesh'].split(',')]
            if len(mesh) != 4 or any(v < 0 for v in mesh) or mesh[2] > mesh[1]:
                raise ValueError('Invalid player mesh work')
            samples[-1].update(player_mesh_draws=mesh[0]/n, player_source_indices=mesh[1]/n,
                player_GE_indices=mesh[2]/n, player_packet_builds=mesh[3]/n,
                player_index_reduction_pct=100*(1-mesh[2]/mesh[1]) if mesh[1] else 0,
                cpu_over_budget_frames=int(b['cpu_over_budget']), over_50ms_frames=int(b['over_50ms']))
            if order[index] != 6: samples[-1]['geometry_ms'] = None
        if city_plan:
            plan = [int(v) for v in b['plan'].split(',')]
            if len(plan) != 6 or any(v < 0 for v in plan) or plan[1] > plan[0] or plan[5] > plan[2]:
                raise ValueError('Invalid city plan work')
            samples[-1].update(zip(('plan_lookups','plan_hits','plan_builds','plan_build_vertices','plan_indices','plan_failures'),
                                   (v/n for v in plan)))
        if city_material or resolution or city_chain:
            material = [int(v) for v in b['material'].split(',')]
            if len(material) != 6 or any(v < 0 for v in material) or material[0] > n or material[3] > material[2] or not 32*material[4] <= material[5] <= 1024*material[4]:
                raise ValueError('Invalid material work')
            if city_material and order[index] != 10 and any(material[:4]):
                raise ValueError('Ordering work in a reference mode')
            if order[index] == 8 and material[5] != 1024*material[4]:
                raise ValueError('Reference palette was trimmed')
            samples[-1].update(zip(('material_sorted_frames','material_entries','material_runs_before','material_runs_after','palette_uploads','palette_bytes'),
                                   (v/n for v in material)))
        if city_partial:
            work = [int(v) for v in b['partial'].split(',')]
            if len(work)!=6 or any(v<0 for v in work) or work[2]+work[3]>work[1] or work[4]>work[3] or work[5]>27*work[4]:
                raise ValueError('Invalid partial plan work')
            if not (city_prep or arrow_compare or arrow_center or arrow_early or vehicle_near or prop_bounds or material_clip or static_props) and order[index] not in (15,16) and any(work):
                raise ValueError('Partial plan work in a reference mode')
            samples[-1].update(zip(('partial_batches','partial_source_triangles','partial_certified_triangles','partial_live_triangles','partial_clip_calls','partial_emitted_vertices'),(v/n for v in work)))
            samples[-1]['partial_revisits_removed']=(work[1]-work[3])/n
        elif city_chain:
            chain = [int(v) for v in b['chain'].split(',')]
            if len(chain)!=6 or any(v<0 for v in chain) or chain[1]>chain[0] or chain[2]>chain[0] or not 3*chain[3]<=chain[4]<=32*chain[3]:
                raise ValueError('Invalid city chain work')
            if order[index]!=13 and any(chain):
                raise ValueError('Chain work in the reference mode')
            samples[-1].update(zip(('chain_lookups','chain_hits','chain_builds','chain_calls','chain_batches','chain_compiled_words'),(v/n for v in chain)))
            samples[-1]['city_dispatches_removed']=(chain[4]-chain[3])/n
        if static_props:
            resident = [int(v) for v in b['resident'].split(',')]
            if len(resident)!=6 or any(v<0 for v in resident) or resident[2]>resident[1]*24 or resident[3]>resident[1]*24:
                raise ValueError('Invalid retained prop work')
            if order[index]==18 and any(resident[:4]):
                raise ValueError('Retained props active in the copying reference')
            samples[-1].update(zip(('resident_draws','resident_vertices','readback_copy_bytes_saved','submission_copy_bytes_saved','resident_published_bytes','resident_allocation_fallbacks'),(v/n for v in resident)))
        if city_prep or arrow_center or arrow_compare:
            centers = [int(v) for v in b['centers'].split(',')]
            if len(centers)!=6 or any(v<0 for v in centers) or centers[1]+centers[2]+centers[4]!=centers[0] or centers[3]>centers[0] or centers[5]>centers[2]:
                raise ValueError('Invalid billboard center work')
            if (order[index]==27 or (arrow_compare and order[index] in (25,26))) and any(centers):
                raise ValueError('Billboard center cache active in reference')
            samples[-1].update(zip(('center_queries','center_hits','center_computed','center_view_changes','center_fallbacks','center_evictions'),(v/n for v in centers)))
            samples[-1]['center_dots_avoided']=3*centers[1]/n
        if city_prep or arrow_early or arrow_compare:
            arrows = [int(v) for v in b['arrows'].split(',')]
            if len(arrows)!=6 or any(v<0 for v in arrows) or arrows[1]+arrows[2]>arrows[0] or arrows[3]>6*arrows[0] or arrows[4]!=3*arrows[1] or arrows[5]!=2*arrows[1]:
                raise ValueError('Invalid early arrow work')
            if (order[index]==25 or (arrow_compare and order[index]==28)) and any(arrows):
                raise ValueError('Early arrows active in reference')
            samples[-1].update(zip(('arrow_queries','arrow_rejections','arrow_fallbacks','arrow_plane_tests','avoided_billboard_dots','avoided_arrow_matrices'),(v/n for v in arrows)))
        if (city_prep or (arrow_compare and order[index] in (16,29))) and centers[0]+arrows[1]!=arrows[0]:
            raise ValueError('Combined arrow work does not reconcile')
        if city_prep or prop_bounds or arrow_compare:
            bounds = [int(v) for v in b['bounds'].split(',')]
            if len(bounds)!=6 or any(v<0 for v in bounds) or bounds[1]+bounds[2]>bounds[0] or bounds[3]>6*(bounds[0]-bounds[2]) or (not bounds[1] and any(bounds[4:])):
                raise ValueError('Invalid early prop bounds work')
            if order[index]==21 and any(bounds):
                raise ValueError('Early prop bounds active in reference')
            samples[-1].update(zip(('bound_queries','bound_rejections','unknown_bounds','bound_plane_tests','rejected_prop_vertices','rejected_prop_triangles'),(v/n for v in bounds)))
        if material_clip:
            classify = [int(v) for v in b['classify'].split(',')]
            if len(classify)!=6 or any(v<0 for v in classify) or sum(classify[3:])!=classify[1]:
                raise ValueError('Invalid material classification work')
            if order[index]==19 and any(classify):
                raise ValueError('Material classification active in reference')
            samples[-1].update(zip(('classified_batches','classified_triangles','classified_vertices','accepted_triangles','rejected_triangles','clipper_calls'),(v/n for v in classify)))
            samples[-1]['clipper_calls_removed']=(classify[3]+classify[4])/n
        if vehicle_near:
            contacts = [int(v) for v in b['contacts'].split(',')]
            if len(contacts)!=12 or any(v<0 for v in contacts) or contacts[1]+contacts[2]>contacts[0] or contacts[1]>contacts[7] or sum(contacts[8:])>p[5]:
                raise ValueError('Invalid vehicle contact work or timings')
            if order[index]==23 and any(contacts[i] for i in (1,7,8)):
                raise ValueError('Early vehicle range active in reference')
            samples[-1].update(zip(('contact_calls','contact_far_skips','contact_body_queries','contact_limb_queries','contact_candidates','contact_hits','contact_history_resolves','contact_snapshots'),(v/n for v in contacts[:8])))
            samples[-1]['contact_phases_ms']=dict(zip(('range','body','query','history'),(ms(v) for v in contacts[8:])))
            samples[-1]['vehicle_contact_ms']=ms(p[5])
        if city_prep or arrow_compare or arrow_center or arrow_early or vehicle_near or material_clip or prop_bounds:
            props = [int(v) for v in b['prop_us'].split(',')]
            if len(props)!=6 or any(v<0 for v in props) or sum(props)>c[10]:
                raise ValueError('Invalid nested prop timings')
            samples[-1]['prop_phases_ms']=dict(zip(('remainder','placed','traffic','doors_barriers','other_scenery','combat'),(ms(v) for v in props)))
        if city_prep or arrow_compare:
            work = [int(v) for v in b['prop_work'].split(',')]
            if len(work)!=12 or any(v<0 for v in work) or work[0]!=2*n or work[8]>9*work[7] or sum(work[10:])>props[3]:
                raise ValueError('Invalid door/barrier work or nested timings')
            samples[-1].update(zip(('door_scopes','door_bones_built','door_bones_reused','door_vertex_cache_hits','door_vertex_cache_misses','door_skinned_vertices','door_clip_batches','door_clip_input_triangles','door_clip_output_triangles','door_draws'),(v/n for v in work[:10])))
            samples[-1]['door_pose_ms']=ms(work[10])
            samples[-1]['door_clip_ms']=ms(work[11])

        if city_prep:
            work = [int(v) for v in b['prep'].split(',')]
            if len(work)!=6 or any(v<0 for v in work) or work[1]+work[2]!=work[0] or work[0]<n or work[4]>512*work[1] or work[5]>1024*work[1]:
                raise ValueError('Invalid city preparation reuse work')
            if order[index]==30 and (work[1] or any(work[4:])):
                raise ValueError('City preparation reused in reference')
            samples[-1].update(zip(('prepare_requests','prepare_hits','prepare_builds','prepare_invalidations','reused_visible_objects','reused_draw_entries'),(v/n for v in work)))

        if city_replay:
            work = [int(v) for v in b['replay'].split(',')]
            if len(work)!=8 or any(v<0 for v in work) or sum(work[1:4])>work[0] or work[4]>16384*work[2] or work[5]>1024*work[1] or (not work[1] and any(work[5:])):
                raise ValueError('Invalid retained city command work')
            if order[index]==32 and any(work):
                raise ValueError('Retained city commands active in reference')
            samples[-1].update(zip(('replay_lookups','replay_hits','replay_captures','replay_rejected_captures','replay_compiled_bytes','replay_avoided_entries','replay_avoided_triangle_tests','replay_avoided_clipping_candidates'),(v/n for v in work)))

        if resolution:
            q = {10:4,11:3,12:2}[order[index]]
            width, height = 480*q//4, 272*q//4
            actual = [int(v) for v in b['resolution'].split(',')]
            expected = [width*height*n, (width+1)*(height+1)*2*n if q<4 else 0, n if q<4 else 0]
            if actual != expected:
                raise ValueError('Resolution/copy work does not match the measured mode')
            samples[-1].update(world_pixels=actual[0]/n, copy_bytes=actual[1]/n, resolves=actual[2]/n,
                world_pixel_reduction_pct=100*(1-width*height/(480*272)))
    hotspots=[];hotspot_summary={}
    if city_chain and not partial_normal:
        hotspot_summary=next((fields(s) for s in lines if s.startswith('HOTSPOTS ')),{})
        if hotspot_summary.get('frames')!='60' or hotspot_summary.get('stride')!='8':
            raise ValueError('Incomplete hotspot sampling window')
        seen=set()
        for line in lines:
            if not line.startswith('BATCH '):continue
            row={k:int(v) for k,v in fields(line).items()}
            key=(row['instance'],row['index'],row['pass'])
            if key in seen or not 0<=row['samples']<=row['visits'] or row['us']<row['max_us'] or any(v<0 for v in row.values()):
                raise ValueError('Invalid batch hotspot record')
            seen.add(key)
            row['mean_us']=row['us']/row['samples'] if row['samples'] else None
            row['estimated_ms_per_frame']=row['mean_us']*row['visits']/60000 if row['samples'] else None
            row['source_triangles_per_visit']=row['source_triangles']/row['visits'] if row['visits'] else 0
            hotspots.append(row)
        if sum(h['visits'] for h in hotspots)+int(hotspot_summary['dropped'])!=int(hotspot_summary['visits']):
            raise ValueError('Hotspot visit accounting does not reconcile')
        hotspots.sort(key=lambda h:h['estimated_ms_per_frame'] or 0,reverse=True)
    modes = []
    for mode in sorted(set(order)):
        name = names[mode]
        group = [s for s in samples if s['mode'] == mode]
        metrics = [k for k, v in group[0].items() if isinstance(v, (float, int)) and
                   k not in ('mode', 'index', 'frames', 'elapsed_us')]
        average = {k: sum(s[k] for s in group)/len(group) for k in metrics}
        average['fps'] = 1e6*sum(s['frames'] for s in group)/sum(s['elapsed_us'] for s in group)
        modes.append(dict(mode=mode, name=name, frames=sum(s['frames'] for s in group), averages=average,
                          instrumented=city_chain and mode==14,
                          production_visuals=not workload or mode in (0,1,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33),
                          blocks=[s['index'] for s in group],
                          frame_ms_range=[min(s['frame_ms'] for s in group), max(s['frame_ms'] for s in group)]))
    return dict(build=header['build'], stage=header['stage'], modes=modes, blocks=samples, hotspots=hotspots, hotspot_summary=hotspot_summary, city_partial=city_partial, static_props=static_props, material_clip=material_clip, prop_bounds=prop_bounds, vehicle_near=vehicle_near, arrow_early=arrow_early, arrow_center=arrow_center, arrow_compare=arrow_compare, city_prep=city_prep, city_replay=city_replay, normal_before_after=partial_normal,
        geometry_reduced=city_mesh or ((city_material or resolution or city_chain) and header.get("mesh_reduced")=="1"),
        identical_first_clip=len({s['clip_bits'] for s in samples}) == 1,
        city_draws_range=[min(s['city_work_per_frame'][0] for s in samples), max(s['city_work_per_frame'][0] for s in samples)],
        limits=([
            'Only retained city command replay changes. Exact preparation reuse, EARLY, center cache, bounds, vehicle NEAR and partial city plans stay enabled.',
            'A replay requires exact reused preparation, unchanged resource policy/water frame, and a complete relocated list that fits the existing 16 KiB arena. Changed cameras render normally.',
            'GPU draw counts and geometry remain live work. Replayed CPU classification, clipping and entry visits are skipped; only the new counters quantify avoided CPU work.',
        ] if city_replay else []) + ([
            'Only full city preparation versus exact preparation reuse changes. EARLY, center cache, prop bounds, vehicle NEAR and partial city plans stay enabled.',
            'Reuse requires identical camera planes and clip matrix plus unchanged source selection and world state. Pending or special-transition draws cannot be retained; current-frame actor cones are unavailable until validation.',
            'Reused object/entry counts describe retained CPU metadata, not removed geometry. City draw work and whole-frame timing remain the performance criteria.',
        ] if city_prep and not city_replay else []) + ([
            'Balanced four-condition comparison: REF, EARLY alone, CACHE alone, and BOTH; normal settings use BOTH before and after the sweep.',
            'Only the two arrow policies change. Vehicle NEAR, prop bounds and city partial plans stay enabled. Prop-bound counters expose changing rejection work at the current angle.',
            'Choose policies by whole-frame timing and presentation. Individual scope timers include preemption and can shift with scheduling; they do not prove overall regressions.',
        ] if arrow_compare else []) + ([
            'The 27/28/28/27 comparison changes only exact world-arrow center reuse. Early arrow bounds stay disabled; vehicle distance checks, prop bounds and partial city plans stay enabled.',
            'Every lookup compares all view and position input bits. Changed inputs use the original double dot products. Scale and animation remain live; no culling result or posed geometry is cached.',
            'Hits count three avoided double dot products. View changes, misses, fallbacks and capacity evictions are reported; moving cameras can remove the opportunity for reuse.',
        ] if arrow_center else []) + ([
            'The 25/26/26/25 comparison changes only early static-world arrow rejection. Vehicle distance checks, prop bounds and partial city plans stay enabled.',
            'The padded whole-animation envelope is bank-local; visibility is evaluated against the current camera every draw. Survivors retain the original billboard and geometry path.',
            'Avoided dots and matrices count skipped work, not estimated milliseconds; the early test itself has a cost. Owner admission and animation clocks are unchanged.',
        ] if arrow_early else []) + ([
            'The 23/24/24/23 comparison changes only the early vehicle-distance gate. Prop bounds, partial city plans and retained props stay enabled.',
            'Far misses save resolved pose inputs; exact previous limb origins are reconstructed before a later near query. Physics steps and collision responses are unchanged.',
            'Contact counters belong to the logic frame. Range/body/query/history timers are subsets of vehicle-contact wall time, including preemption.',
        ] if vehicle_near else []) + ([
            'The 21/22/22/21 comparison switches only early bind-pose prop bounds. City partial plans and retained props stay enabled; material classification stays disabled.',
            'Load-time bounds cover immutable single-bone bind poses, including each door mirror. Animated props bypass them, and current camera planes are checked every draw.',
            'Rejected vertices/triangles describe source geometry in rejected prop passes, not measured CPU instructions or GPU work removed.',
        ] if prop_bounds else []) + ([
            'The 19/20/20/19 comparison switches only current-draw material classifications. City partial plans and retained props stay enabled; live simulation continues.',
            'The optimized path emits the same expanded vertex packets and ordering. It avoids polygon clipping only when current input classifications prove the reference result; no prior-frame view or clipped geometry is reused.',
            'Normal settings bracket the comparison and are restored on exit. Check default_classify in the capture before interpreting the normal blocks.',
        ] if material_clip else []) + ([
            'The 18/17/17/18 comparison keeps city partial plans on throughout. Only static prop retention changes; animated props and live simulation continue.',
            'Retained world-space vertices are protected until GE completion. Copy savings count actual skipped CPU copies; they are not a frame-time estimate.',
        ] if static_props else []) + ([
            'Partial plans retain guard-safe index spans and fully offscreen rejection certificates. Only uncertain triangles revisit current planes; no clipped vertices or stale camera results are reused.',
            ('Normal settings bracket the balanced 10/15/15/10 comparison. Mode 16 calls the same restoration function as test exit; its final cache stays live after the test. It includes benchmark sampling overhead.' if partial_normal else 'Chains are disabled in all modes. The balanced 10/15/15/10 blocks compare whole-frame reference versus partial plans. The final profile-only block uses the reference.'),
            'Source minus live triangles counts avoided per-triangle visits inside batches handled by partial plans; it is not a direct instruction or timing estimate.',
        ] if city_partial and not (city_prep or arrow_compare or arrow_center or arrow_early or vehicle_near or prop_bounds or material_clip or static_props) else []) + ([
            'Mode 14 profiles the native reference separately: one eighth of draw entries per frame, rotating sampling position, plus city preparation scopes. Its frame time is not an optimization result. Batch times include GPU memory contention; estimates rank work and are not exact additive timings.',
            'Both comparison modes render at native resolution with the same mesh, city plans, material order and palettes. Chains flatten existing packet words for current guard-safe opaque runs.',
            'Prepared draw records are compared every frame. Camera movement can reuse a chain only while those records still match; no visibility decision is borrowed from the old view.',
            'Compilation is bounded and included in frame cost. Chain batches count the logical draws retained; dispatches removed count batches minus submitted chains. Publication uses original batch weights.',
        ] if city_chain and not city_partial else []) + ([
            'All modes retain the same city, actors, effects and live simulation. Mode 10 is native; modes 11/12 rasterize the world at 75%/50% dimensions and upscale before the native HUD.',
            'Lower resolution reduces pixel coverage, not triangles or draw calls. World-pixel counts are target area, not fragment counts; overlap, texture traffic and resolve cost require whole-frame timing.',
            'The retired depth buffer holds the resolve source, without additional framebuffer allocation or texture eviction. CPU resolve submission is included in the other-draw scope.',
        ] if resolution else []) + ([
            'All material modes retain the same mesh reduction, city plans and player strips. Mode 8 is the previous renderer; 9 trims palettes; 10 also sorts opaque materials.',
            'Palette counts cover all sampled indices, including mips and animated water. Palette byte counters include this stage bank in city and prop draws.',
            'Opaque ordering may change depth ties; alpha and instance ordering are preserved. Host geometry/state checks and emulator pixel comparisons are not whole-game visual certification.',
        ] if city_material else []) + ([
            'All modes use the reduced city mesh. There is no original-mesh control in this capture; mode 0 disables only player strips and city plans.',
            'Load-time merges remove subdivision triangles with bounded position/UV error and exact midpoint colours. This is not pixel-identical geometry.',
        ] if city_mesh else []) + ([
            'All city-plan modes retain intended visuals; uncertain geometry uses the original clipper. Coarse timings are identical across modes.',
            'Plans may submit additional off-screen geometry. Compare total frame time and plan-build work as well as CPU clipping counts.',
        ] if city_plan else [
            'City-direct bypasses CPU clipping and may lose geometry; no-player/no-city omit rendering. These are workload ceilings, not production optimizations.',
            'City preparation and all gameplay simulation remain active. Modes other than timers retain coarse timings only.',
        ] if workload else []) + [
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
