#!/usr/bin/env python3
"""Prepare optional far facade replacements on the computer.

Combine backed windows within each authored record. Bake distant opaque city
blocks into shaded geometry and retain patterned materials on landmarks. Ship
only sampled composite pages, with prepared mips down to eight pixels.
"""
import argparse,json,struct,subprocess,sys,hashlib,re,copy,zlib
from collections import defaultdict
from bisect import bisect_right
from pathlib import Path
import numpy as np
from PIL import Image
from grind_far_surfaces import Triangle,city_clamp_mask,compose,retain_opaque_backing,compose_backed_layers
from grind_far_atlas import Atlas,indexed
from grind_window_shading import bake_window_backings
from grind_opaque_materials import bake_building_materials
from grind_opaque_shells import simplify_opaque_shells
from prepare_grind_far_signs import texture_bank,attrs
from package import GRIND_CITY_FILES, asset_manifest, checksums, grind_city_input_crc32
from stage_ownership import placement_data
H=struct.Struct('<4s11I6f');O=struct.Struct('<4f4I');B=struct.Struct('<2I4H');V=struct.Struct('<2fI3f')

def fnv(data,key=2166136261):
    for x in data:key=((key^x)*16777619)&0xffffffff
    return key

def align(data,n=16):data.extend(bytes((-len(data))%n))

def mip_image(image):
    # One palette shared by the base and every mip; no runtime conversion.
    pictures=[image.convert('RGB')]
    while pictures[-1].width>8:pictures.append(pictures[-1].resize((pictures[-1].width//2,)*2,Image.Resampling.BOX))
    samples=Image.new('RGB',(image.width,sum(p.height for p in pictures)));y=0
    for p in pictures:samples.paste(p,(0,y));y+=p.height
    palette=samples.quantize(colors=256,method=Image.Quantize.MEDIANCUT,dither=Image.Dither.NONE)
    rgb=np.array(palette.getpalette(),np.uint8).reshape(256,3);rgba=np.column_stack((rgb,np.full(256,255,np.uint8)))
    payload=bytearray(rgba.tobytes());base=None
    for p in pictures:
        ix=np.asarray(p.quantize(palette=palette,dither=Image.Dither.NONE));w,h=p.size;stride=max(16,w)
        y,x=np.mgrid[:h,:stride];at=(y//8)*stride*8+(x//16)*128+(y%8)*16+x%16
        pix=np.empty(stride*h,np.uint8);pix[at]=ix[:,np.minimum(x[0],w-1)]
        payload.extend(pix.tobytes())
        if base is None:base=bytes(payload)
    return base,bytes(payload),len(pictures)-1

# Reserve the first three pages for the previously prepared whole facades.
# Partially covered windows share at most one more 256x256 indexed mip chain.
APPROVED_TEXTURE_BUDGET = 265344
DEFAULT_TEXTURE_BUDGET = 353792
LEGACY_RECORDS = {36,37}


def atlas_storage(atlas):
    total=0
    for image in atlas.finish():
        width=max(image.size);total+=1024
        while width>=8:
            total+=max(16,width)*width;width//=2
    return total


def compact_geometry(pool, stride, batches, start_field, count_field):
    """Move live contiguous ranges together, retaining every shared alias."""
    ranges=sorted((b[start_field],b[start_field]+b[count_field]) for b in batches if b[3] and b[count_field])
    spans=[]
    for start,end in ranges:
        if spans and start<=spans[-1][1]:
            spans[-1][1]=max(end,spans[-1][1])
        else:
            spans.append([start,end])
    starts=[start for start,end in spans]
    offsets=[]
    packed=bytearray()
    for start,end in spans:
        offsets.append(len(packed)//stride-start)
        packed.extend(pool[start*stride:end*stride])
    for b in batches:
        if b[3] and b[count_field]:
            b[start_field]+=offsets[bisect_right(starts,b[start_field])-1]
        else:
            b[start_field]=b[count_field]=0
    return packed


def prepare(data,texture_budget=DEFAULT_TEXTURE_BUDGET,opaque_buildings=True,compact=True):
    h=list(H.unpack_from(data));textures=texture_bank(data,h[6],h[1]);objects=[list(O.unpack_from(data,h[7]+i*32)) for i in range(h[2])]
    batches=[list(B.unpack_from(data,h[8]+i*16)) for i in range(h[3])]
    vertices=bytearray(data[h[9]:h[9]+h[4]*24]);indices=bytearray(data[h[10]:h[10]+h[5]*2]);atlas=Atlas(False);patches=[];removed=set()
    originals={};ownership={};records=defaultdict(list)
    for oi,o in enumerate(objects):
        # Instances/props have different ownership and remain unchanged. Never
        # join separate source records: their sector/LOD admission is independent.
        if o[6]!=2 or not o[7]:continue
        for bi in range(o[4],o[4]+o[5]):
            b=batches[bi];ix=struct.unpack_from('<%dH'%b[3],indices,b[1]*2);ownership[bi]=oi
            rows=np.asarray([attrs(row) for row in V.iter_unpack(vertices[b[0]*24:(b[0]+b[2])*24])])
            mode=city_clamp_mask(rows[:,:2],b[4]) if len(ix) and not b[5]&4 else 0
            originals[bi]=[Triangle(rows[list(ix[k:k+3])],b[4],b[5],(bi,k//3),clamp_mask=mode) for k in range(0,len(ix),3)]
            records[o[7]].extend(originals[bi])
    candidates=[]
    for record,ts in records.items():
        outputs,_=compose(ts,textures,tolerance=2.,edge_tolerance=2.,max_size=128,blend='city')
        for p in outputs:
            if record not in LEGACY_RECORDS and not retain_opaque_backing(p,ts):continue
            owner=min(bi for bi,k in p['sources'] if not batches[bi][5]&1)
            area=0.
            for bi,k in p['sources']:
                v=originals[bi][k].vertices[:,6:9];area+=float(np.linalg.norm(np.cross(v[1]-v[0],v[2]-v[0])))/2
            # Repeated coverage is the GPU work this pass removes. A heavily
            # tessellated single layer must not displace a useful facade.
            saved_area=max(0.,area-float(np.prod(p['world_extent'])))
            p.update(owner=ownership[owner],record=record,saved_area=saved_area)
            candidates.append(p)
    # Keep the accepted 703--705 conversion as one transaction. Partial
    # composition of a record can temporarily require more material slots;
    # all of its replacements together fit the original directory.
    for p in candidates:
        if p['record'] not in LEGACY_RECORDS:continue
        page,x,y,w,hh=atlas.add(p['image']);p.update(page=page,xy=(x,y))
        patches.append(p);removed.update(p['sources'])
    if atlas_storage(atlas)>texture_budget:
        raise ValueError('Texture budget cannot retain existing facade surfaces')
    additions=sorted((p for p in candidates if p['record'] not in LEGACY_RECORDS),
        key=lambda p:(-p['saved_area']/(p['image'].width*p['image'].height),p['record'],p['sources'][0]))
    def fits_slots(trial_patches, trial_removed):
        # Existing object directories have a fixed number of material slots.
        # Retaining any part of an alpha triangle also retains its ordered slot.
        retained={tuple(t['source']) for q in trial_patches for t in q.get('retained',[])}
        for oi in {ownership[bi] for bi,k in trial_removed}:
            o=objects[oi];opaque=set();alpha=0
            for bi in range(o[4],o[4]+o[5]):
                if any(t.source not in trial_removed or t.source in retained for t in originals[bi]):
                    b=batches[bi]
                    if b[5]&1:alpha+=1
                    else:opaque.add((b[4],b[5]))
            for q in trial_patches:
                if q['owner']==oi:opaque.add((h[1]+q['page'],q['flags']))
            if len(opaque)+alpha>o[5]:return False
        return True

    skipped_budget=skipped_capacity=skipped_topology=0
    def place(additions, budget):
        nonlocal atlas,removed,patches,skipped_budget,skipped_capacity,skipped_topology
        for p in additions:
            if not removed.isdisjoint(p['sources']):continue
            retained=[tuple(t['source']) for t in p.get('retained',[])]
            # Keep the original ordered translucent surface when baking the
            # overlap would split any single input triangle into a fan.
            if len(retained)!=len(set(retained)) or 2+len(retained)>len(p['sources']):
                skipped_topology+=1;continue
            trial=copy.deepcopy(atlas)
            page,x,y,w,hh=trial.add(p['image'])
            if atlas_storage(trial)>budget:
                skipped_budget+=1;continue
            p.update(page=page,xy=(x,y))
            trial_removed=removed|set(p['sources'])
            trial_patches=patches+[p]
            if not fits_slots(trial_patches,trial_removed):
                skipped_capacity+=1;continue
            atlas=trial;removed=trial_removed;patches=trial_patches
    place(additions,min(texture_budget,APPROVED_TEXTURE_BUDGET))
    # Retain the accepted whole-facade pages first. The bounded additional
    # page targets translucent panels that only partly overlap their backing.
    additions=[]
    for record,ts in records.items():
        available=[t for t in ts if t.source not in removed]
        outputs,_=compose_backed_layers(available,textures)
        for p in outputs:
            owner=next(ownership[bi] for bi,k in p['sources'] if not batches[bi][5]&1)
            p.update(owner=owner,record=record,saved_area=p['covered_alpha_area'])
            additions.append(p)
    additions.sort(key=lambda p:(not any(originals[bi][k].texture==39 for bi,k in p['sources']),
                                 -p['saved_area']/(p['image'].width*p['image'].height),p['record'],p['sources'][0]))
    place(additions,texture_budget)
    pages=atlas.finish()
    # Square pages allow complete, supported PSP chains through 8x8.
    pages=[p.resize((max(p.size),)*2,Image.Resampling.NEAREST) for p in pages]
    changed=[]
    retained={}
    for p in patches:
        for t in p.get('retained',[]):retained.setdefault(tuple(t['source']),[]).append(np.array(t['vertices']))
    changed_objects=sorted({ownership[bi] for bi,k in removed})
    for oi in changed_objects:
        o=objects[oi];runs=[]
        for bi in range(o[4],o[4]+o[5]):
            ts=[]
            for t in originals[bi]:
                if t.source not in removed:ts.append(t.vertices)
                else:ts.extend(retained.get(t.source,[]))
            if ts:runs.append((batches[bi][4],batches[bi][5],ts))
        for p in patches:
            if p['owner']!=oi:continue
            v=np.array(p['vertices']);x,y=p['xy'];page=atlas.finish()[p['page']]
            v[:,0]=(v[:,0]*p['image'].width+x)/page.width;v[:,1]=(v[:,1]*p['image'].height+y)/page.height
            runs.append((h[1]+p['page'],p['flags'],[v[p['indices'][i:i+3]] for i in range(0,6,3)]))
        groups={};alpha=[]
        for tex,flags,tri in runs:
            if flags&1:alpha.append((tex,flags,tri))
            else:groups.setdefault((tex,flags),[]).extend(tri)
        runs=[(tex,flags,tri) for (tex,flags),tri in groups.items()]+alpha
        assert len(runs)<=o[5],(oi,len(runs),o[5])
        points=[]
        for j,bi in enumerate(range(o[4],o[4]+o[5])):
            if j>=len(runs):batches[bi][3]=0;continue
            tex,flags,tri=runs[j];vo=len(vertices)//24;io=len(indices)//2;unique={};ni=0
            for t in tri:
                for v in t:
                    color=sum(int(round(v[2+k]))<<(8*k) for k in range(4))
                    packed=V.pack(*v[:2],color,*v[6:9])
                    if packed not in unique:unique[packed]=len(unique);vertices.extend(packed)
                    indices.extend(struct.pack('<H',unique[packed]));ni+=1;points.append(v[6:9])
            batches[bi]=[vo,io,len(unique),ni,tex,flags]
        if points:
            points=np.array(points);o[3]=max(o[3],float(np.sqrt(((points-np.array(o[:3]))**2).sum(axis=1)).max())+.01)
        changed.append(dict(object=oi,triangles_before=sum(len(originals[bi]) for bi in range(o[4],o[4]+o[5])),triangles_after=sum(batches[bi][3]//3 for bi in range(o[4],o[4]+o[5])),batches_before=o[5],batches_after=len(runs),record=o[7]))
    backing_shading=bake_window_backings(objects,batches,vertices,indices,textures)
    opaque_materials=None
    opaque_shells=None
    stored_pages=list(range(len(pages)))
    if opaque_buildings:
        page_textures=[np.asarray(p.convert('RGBA'),dtype=float) for p in pages]
        opaque_materials=bake_building_materials(objects,batches,vertices,indices,textures+page_textures)
        opaque_shells=simplify_opaque_shells(objects,batches,vertices,indices)
        # The colour-only walls no longer need their composite atlas on the
        # PSP. Keep just the pages still sampled by a live material, with one
        # lower base mip for the far landmark windows. UVs remain normalized.
        live_pages={b[4]-h[1] for b in batches if b[4]>=h[1] and b[3] and not b[5]&4}
        stored_pages=sorted(live_pages)
        new_id={h[1]+page:h[1]+i for i,page in enumerate(stored_pages)}
        for b in batches:
            if b[4]>=h[1]:b[4]=new_id.get(b[4],0)
        pages=[pages[i].resize((min(128,pages[i].width),)*2,Image.Resampling.BOX) for i in stored_pages]
    old_geometry_bytes=len(vertices)+len(indices)
    if compact:
        vertices=compact_geometry(vertices,V.size,batches,0,2)
        indices=compact_geometry(indices,2,batches,1,3)
    compacted_bytes=old_geometry_bytes-len(vertices)-len(indices)
    newtex=[];chains=[]
    for page in pages:
        base,chain,levels=mip_image(page);newtex.append(base);chains.append((chain,levels))
    oldtex=[list(struct.unpack_from('<4H2I',data,h[6]+i*16)) for i in range(h[1])]
    out=bytearray(80);h[6]=len(out);out.extend(bytes((h[1]+len(pages))*16));align(out)
    h[7]=len(out);out.extend(b''.join(O.pack(*o) for o in objects));align(out)
    h[8]=len(out);out.extend(b''.join(B.pack(*b) for b in batches));align(out)
    h[9]=len(out);out.extend(vertices);align(out);h[10]=len(out);out.extend(indices);align(out);h[11]=len(out)
    for i,t in enumerate(oldtex):
        chunk=data[t[4]:t[5]+t[0]*t[1]];t[4],t[5]=len(out),len(out)+1024;out.extend(chunk);align(out)
        struct.pack_into('<4H2I',out,h[6]+i*16,*t)
    for i,(p,base) in enumerate(zip(pages,newtex)):
        at=len(out);out.extend(base);align(out);struct.pack_into('<4H2I',out,h[6]+(h[1]+i)*16,p.width,p.height,0,0,at,at+1024)
    old_count=h[1];h[1]+=len(pages);h[4]=len(vertices)//24;h[5]=len(indices)//2;H.pack_into(out,0,*h)
    # Preserve the measured residency priorities of all existing textures.
    # New page estimates inherit the largest contributing surface's share of
    # each source texture's world area. These are priorities, not GPU timings.
    source=Path(__file__).resolve().parents[2]/'psp/src/stage_texture_usage.inc'
    weights=list(map(int,re.search(r'stage_texture_weight_6_windows\[\]=\{([^}]+)',source.read_text())[1].split(',')))
    assert len(weights)==old_count
    oldh=H.unpack_from(data);area=np.zeros(old_count)
    for bi in range(oldh[3]):
        b=B.unpack_from(data,oldh[8]+bi*16)
        if b[5]&4 or not b[3]:continue
        ix=np.frombuffer(data,dtype='<u2',count=b[3],offset=oldh[10]+b[1]*2).reshape(-1,3)
        vs=np.array([V.unpack_from(data,oldh[9]+(b[0]+k)*24)[3:] for k in range(b[2])]);p=vs[ix]
        area[b[4]]+=np.linalg.norm(np.cross(p[:,1]-p[:,0],p[:,2]-p[:,0]),axis=1).sum()
    extra=np.zeros(len(atlas.finish()))
    for patch in patches:
        shares={}
        for bi,k in patch['sources']:
            t=originals[bi][k];p=t.vertices[:,6:9];a=np.linalg.norm(np.cross(p[1]-p[0],p[2]-p[0]))
            shares[t.texture]=shares.get(t.texture,0)+a
        extra[patch['page']]+=max(weights[t]*a/area[t] for t,a in shares.items() if area[t]>0)
    # Reserve scarce VRAM for materials that still have textured draws.
    textured={b[4] for b in batches if b[3] and not b[5]&4}
    weights.extend(max(1,round(extra[i])) for i in stored_pages)
    for texture in range(len(weights)):
        if texture not in textured:weights[texture]=0
    surfaces=[dict(record=p['record'],owner=p['owner'],sources=p['sources'],
                   clipped_alpha=p.get('clipped_alpha',False),retained=p.get('retained',[]),
                   discarded_roundoff_area=p.get('discarded_roundoff_area',0.),
                   covered_alpha_area=p.get('covered_alpha_area',0.),
                   backing_preserved=p.get('backing_preserved',False),
                   backing_adjustment=p.get('backing_adjustment',0.),
                   saved_world_area=p['saved_area'],world_extent=p['world_extent'],normal=p['normal'],
                   vertices=p['vertices'],image_size=p['image'].size,page=p['page']) for p in patches]
    report=dict(objects=changed,opaque_materials=opaque_materials,opaque_shells=opaque_shells,stored_facade_pages=stored_pages,backing_shading=backing_shading,patches=len(patches),
                removed_triangles=len(removed),new_texture_bytes=sum(map(len,newtex)),pages=len(pages),
                residency_weights=weights,texture_budget=texture_budget,resident_texture_bytes=sum(len(chain) for chain,_ in chains),
                candidate_patches=len(candidates)+len(additions),skipped_budget=skipped_budget,
                skipped_capacity=skipped_capacity,skipped_topology=skipped_topology,compacted_bytes=compacted_bytes,surfaces=surfaces)
    return bytes(out),report,pages,newtex,chains,old_count

def mips(original,city,pages,bases,chains,old_count):
    h=list(struct.unpack_from('<8I',original));assert h[0]==int.from_bytes(b'JGM3','little') and h[2]==old_count
    layouts=bytearray(original[32:h[5]]);records=bytearray(original[h[5]:h[6]]);pixels=bytearray(original[h[6]:]);ch=H.unpack_from(city)
    for i,(page,base,(chain,levels)) in enumerate(zip(pages,bases,chains)):
        key=fnv(base);layouts.extend(struct.pack('<HBBI',1024,0,levels,key))
        records.extend(struct.pack('<4H6I',old_count+i,page.width,page.height,levels,key,len(pixels),0,len(chain),0,0));pixels.extend(chain)
    h[1]=fnv(city[:ch[9]]);h[2]=ch[1];h[3]+=len(pages);h[4]=len(pixels);h[5]=32+len(layouts);h[6]=h[5]+len(records);h[7]=h[6]+len(pixels)
    assert h[4]<2*1024*1024
    return struct.pack('<8I',*h)+layouts+records+pixels

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--assets',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--texture-budget',type=int,default=DEFAULT_TEXTURE_BUDGET);args=p.parse_args();args.out.mkdir(parents=True,exist_ok=True)
    src=args.assets/'stage6.jgs';city,report,pages,bases,chains,old_count=prepare(src.read_bytes(),args.texture_budget);dest=args.out/'stage6.jgs';dest.write_bytes(city)
    # Facades combine geometry from several original nodes. Their original
    # node centers cannot be used to cull the replacement geometry.
    jrs=bytearray(placement_data(src.with_suffix('.jrs').read_bytes()))
    struct.pack_into('<I',jrs,28,fnv(city[:H.unpack_from(city)[9]]));dest.with_suffix('.jrs').write_bytes(jrs)
    dest.with_suffix('.jgm').write_bytes(mips(src.with_suffix('.jgm').read_bytes(),city,pages,bases,chains,old_count))
    # Reuse the production native visibility preparer, on the computer only.
    import test_stage_derived as derived
    derived.DerivedTests.setUpClass()
    try:
        result=subprocess.run([str(derived.DerivedTests.exe),'unused',str(dest),'6','visibility'],capture_output=True,check=True);dest.with_suffix('.jvo').write_bytes(result.stdout)
    finally:derived.DerivedTests.tearDownClass()
    for i,page in enumerate(pages):page.save(args.out/f'facade-{i}.png')
    source_rows=[]
    for name in GRIND_CITY_FILES:
        size,_,crc=checksums(args.assets/name)
        source_rows.append(dict(path=name,bytes=size,crc32=crc))
    source_key=grind_city_input_crc32(asset_manifest(source_rows))
    sizes=[(args.out/name).stat().st_size for name in GRIND_CITY_FILES]
    output_crcs=[zlib.crc32((args.out/name).read_bytes()) for name in GRIND_CITY_FILES]
    seal=struct.pack('<12I',int.from_bytes(b'GFC1','little'),2,source_key,*sizes,
                     struct.unpack_from('<I',result.stdout,12)[0],*output_crcs)
    (args.out/'ready.bin').write_bytes(seal)
    report['visibility_key']=hex(struct.unpack_from('<I',result.stdout,12)[0]);report['files']={f.name:dict(bytes=f.stat().st_size,sha256=hashlib.sha256(f.read_bytes()).hexdigest()) for f in args.out.glob('stage6.*')}
    key=fnv(city[:H.unpack_from(city)[9]])
    usage='/* Prepared facade residency: original measured weights plus area-share estimates. */\n'
    usage+='static const unsigned stage_texture_weight_6_facades[]={'+','.join(map(str,report['residency_weights']))+'};\n'
    usage+=f'#define STAGE_GRIND_FACADE_USAGE {{0x{key:08x}u,{len(report["residency_weights"])},stage_texture_weight_6_facades}}\n'
    (args.out/'texture-usage.inc').write_text(usage)
    (args.out/'report.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
if __name__=='__main__':main()
