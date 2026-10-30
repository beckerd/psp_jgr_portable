#!/usr/bin/env python3
"""Compare fast/slow native city captures and rank sampled batch deltas.

Batch estimates include memory contention and sampling overhead. They are
ranking evidence, not additive GE costs or a replacement for frame timing.
"""
import argparse
import json
import math
from pathlib import Path
import struct

try:
    from .analyze_ge_schedule import analyze
except ImportError:
    from analyze_ge_schedule import analyze


def compare(fast, slow):
    if (fast['build'],fast['stage']) != (slow['build'],slow['stage']):
        raise ValueError('Both views must use the same build and stage')
    def mode(report, number):
        return next(m for m in report['modes'] if m['mode']==number)['averages']
    if not all(r['hotspot_summary'] for r in (fast,slow)):
        raise ValueError('Both captures must include the separate hotspot block')
    candidate=15 if fast.get('city_partial') else 13
    reference=[mode(r,10) for r in (fast,slow)]
    metrics=('fps','frame_ms','ready_ms','cpu_ms','city_ms','city_prepare_ms','city_draw_ms',
             'noncity_ms','player_ms','props_ms','characters_ms','effects_ms','hud_ms',
             'ge_wait_ms','ticks_per_frame','pedestrians_per_frame')
    totals={k:dict(fast=reference[0][k],slow=reference[1][k],delta=reference[1][k]-reference[0][k]) for k in metrics}
    key=lambda h:(h['index'],h['pass'],h['instance'])
    tables=[{key(h):h for h in r['hotspots']} for r in (fast,slow)]
    dropped=[int(r['hotspot_summary']['dropped']) for r in (fast,slow)]
    rows=[]
    for identity in tables[0].keys() | tables[1].keys():
        pair=[t.get(identity) for t in tables]
        estimates=[h['estimated_ms_per_frame'] if h else None if lost else 0 for h,lost in zip(pair,dropped)]
        rows.append(dict(index=identity[0],pass_id=identity[1],instance=identity[2],
            fast=pair[0],slow=pair[1],delta_estimated_ms=None if None in estimates else estimates[1]-estimates[0]))
    rows.sort(key=lambda h:h['delta_estimated_ms'] if h['delta_estimated_ms'] is not None else -math.inf,reverse=True)
    detail=[next(b for b in r['blocks'] if b['mode']==14)['city_phases_ms'] for r in (fast,slow)]
    eye=[list(map(float,r['blocks'][0]['eye'].split(','))) for r in (fast,slow)]
    return dict(build=fast['build'],stage=fast['stage'],native_reference=totals,
        optimization_effect=[dict(view=name,mode=candidate,cpu_delta_ms=mode(r,candidate)['cpu_ms']-mode(r,10)['cpu_ms'],
            ready_delta_ms=mode(r,candidate)['ready_ms']-mode(r,10)['ready_ms'],
            work_removed=mode(r,candidate)['partial_revisits_removed' if candidate==15 else 'city_dispatches_removed']) for name,r in zip(('fast','slow'),(fast,slow))],
        profile_city_phases_ms={k:dict(fast=detail[0][k],slow=detail[1][k],delta=detail[1][k]-detail[0][k]) for k in detail[0]},
        batch_deltas=rows,eye_distance=math.dist(*eye),dropped_visits=dropped,
        limits=[
            'Totals use the two uninstrumented reference blocks from each view; the fifth block supplies sampling only.',
            'Batch estimates include CPU work, preemption and GPU memory contention. They are not GPU execution times and need not sum to city time.',
            'Source triangles describe pre-clipping input. A nonzero mask marks guarded/clipped work; publications flag sampled calls that published GE commands.',
            'A missing batch is treated as zero only when neither table dropped visits. Unsampled entries have an unknown delta.',
            'Live simulation and different angles can change non-city work. Inspect ticks, pedestrians and non-city totals as well as city costs.',
        ])


def describe_bank(path, rows):
    data=path.read_bytes();h=struct.unpack_from('<4s11I6f',data)
    if h[0]!=b'JGS1':raise ValueError('Expected a JGS1 city bank')
    owners={};objects=[]
    for i in range(h[2]):
        o=struct.unpack_from('<4f4I',data,h[7]+32*i);objects.append(o)
        for b in range(o[4],o[4]+o[5]):owners[b]=i
    for row in rows:
        index=row['index'];obj=index if row['instance'] else owners.get(index)
        if obj is not None and obj<len(objects):
            row['object']=dict(index=obj,center=list(objects[obj][:3]),radius=objects[obj][3])
        if not row['instance'] and index<h[3]:
            b=struct.unpack_from('<II4H',data,h[8]+16*index)
            row['bank_batch']=dict(source_triangles=b[3]//3,texture=b[4],flags=b[5])
            if not b[5]&4 and b[4]<h[1]:
                t=struct.unpack_from('<4H2I',data,h[6]+16*b[4]);row['bank_batch']['texture_size']=list(t[:2])


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('fast',type=Path);p.add_argument('slow',type=Path)
    p.add_argument('--bank',type=Path);p.add_argument('--out',type=Path)
    args=p.parse_args();report=compare(analyze(args.fast.read_text()),analyze(args.slow.read_text()))
    if args.bank:describe_bank(args.bank,report['batch_deltas'])
    output=json.dumps(report,indent=2)+'\n'
    if args.out:args.out.write_text(output)
    else:print(output,end='')


if __name__=='__main__':main()
