#!/usr/bin/env python3
"""Prepare cheaper distant Grind sign packets, retaining nearby art and motion.

Decorative trim uses a representative visible pose. Lettering, moving ad faces,
sector clocks and tickers retain their original animation. Texture regions are
repacked into <=256 pages; the source JGC and every nearby packet stay intact.
"""
from pathlib import Path
import argparse,json,struct,hashlib
import numpy as np
from grind_sign_optimize import H,S,D,V,planar_indices
from grind_far_atlas import crop_texture,indexed
from grind_sign_atlas import SignAtlas

TARGET_TYPES={16,20,21,23,24,27}
TRIM_TEXTURES={14,17,21,22,28,29,30,31,37,38,40,41,43,44}


def texture_bank(data,offset,count):
    out=[]
    for i in range(count):
        w,h,_,layout,clut,pix=struct.unpack_from('<4H2I',data,offset+i*16)
        if layout:
            channel_bits = {1: (5,5,5,1), 2: (5,6,5,0), 3: (4,4,4,4)}[layout >> 4]
            y,x = np.mgrid[:h,:w]
            stride = max(w,8)
            at = (y//8)*stride*8 + (x//8)*64 + (y%8)*8 + x%8
            words = np.frombuffer(data, '<u2', stride*max(8,h), pix)[at]
            rgba = np.full((h,w,4), 255, dtype=np.uint8)
            shift = 0
            for channel,bits in enumerate(channel_bits):
                if bits:
                    mask = (1 << bits) - 1
                    rgba[:,:,channel] = ((words >> shift) & mask) * 255 // mask
                shift += bits
            out.append(rgba.astype(float))
            continue
        palette=np.frombuffer(data[clut:clut+1024],np.uint8).reshape(256,4)
        y,x=np.mgrid[:h,:w];at=(y//8)*w*8+(x//16)*128+(y%8)*16+x%16
        out.append(palette[np.frombuffer(data[pix:pix+w*h],np.uint8)[at]].astype(float))
    return out


def attrs(v):
    return (*v[:2],*((v[2]>>k)&255 for k in (0,8,16,24)),*v[3:])


def pose_bank(data):
    assert data[:4]==b'FRZ1';at=4;poses={}
    while at<len(data):
        slot,batch,vertex,count,frame=struct.unpack_from('<5I',data,at);at+=20
        positions=np.frombuffer(data[at:at+count*12],'<f4').reshape(count,3).copy();at+=count*12
        poses[(slot,batch,vertex)]=(positions,frame)
    assert at==len(data);return poses


def components(indices):
    # UV islands follow source vertex ownership. Repeated disconnected faces
    # sharing the same texture region reuse one atlas allocation.
    parent={i:i for i in indices}
    def root(i):
        while parent[i]!=i:parent[i]=parent[parent[i]];i=parent[i]
        return i
    for k in range(0,len(indices),3):
        a=root(indices[k])
        for i in indices[k+1:k+3]:parent[root(i)]=a
    groups={}
    for i in indices:groups.setdefault(root(i),set()).add(i)
    return list(groups.values())


def prepare(image,jgc,descriptors,poses):
    h=list(H.unpack_from(image));assert h[0:2]==[0x31505347,2]
    ch=struct.unpack_from('<4s17I',jgc);textures=texture_bank(jgc,ch[13],ch[6])
    slots=[list(S.unpack_from(image,h[12]+i*S.size)) for i in range(h[5])]
    draws=[list(D.unpack_from(image,h[13]+i*D.size)) for i in range(h[6])]
    vertices=[list(V.unpack_from(image,h[15]+i*V.size)) for i in range(h[8])]
    indices=struct.unpack_from('<%dH'%h[9],image,h[16]);updates=[struct.unpack_from('<2I',image,h[14]+i*8) for i in range(h[7])]
    types=[struct.unpack_from('<7I',descriptors,100+i*28) for i in range(20)]
    placements=[struct.unpack_from('<HH3f3i3f',descriptors,660+i*40) for i in range(31)]
    batches=[]
    for bone in range(ch[2]):
        first,count=struct.unpack_from('<2I',jgc,ch[9]+bone*48+40)
        for bi in range(first,first+count):
            b=struct.unpack_from('<2I4H',jgc,ch[10]+bi*16)
            if not b[5]&2048:batches.append(b)
    assert len(batches)==h[11]
    atlas=SignAtlas();new_draws=[];new_indices=[];new_updates=[];report=[];new_page_vertices={}
    for si,s in enumerate(slots):
        if s[0]==0xffffffff:continue
        selected=bool(si&1 and types[placements[si//2][0]][0] in TARGET_TYPES)
        old_updates=updates[s[4]:s[4]+s[5]];active=[];frozen=[];moving={}
        for bi,vo in old_updates:
            b=batches[bi]
            if selected and b[4] in TRIM_TEXTURES:
                best,frame=poses[(si,bi,vo)]
                for k,p in enumerate(best):vertices[vo+k][3:6]=p.tolist()
                frozen.append(dict(batch=bi,texture=b[4],vertices=b[2],pose=frame))
            else:
                active.append((bi,vo))
                for k in range(b[2]):moving[vo+k]=bi
        begin=len(new_draws);before_triangles=sum(d[3]//3 for d in draws[s[1]:s[3]])
        uv_rewrites={};regions=[];old_pass=s[1:4].copy()
        for pass_id in range(2):
            s[1+pass_id]=len(new_draws);packets=[]
            for old in draws[old_pass[pass_id]:old_pass[pass_id+1]]:
                d=old.copy();ix=list(indices[d[1]:d[1]+d[3]])
                if selected:
                    size=textures[d[4]].shape[:2][::-1]
                    ix=planar_indices([vertices[d[0]+i] for i in range(d[2])],ix,
                        {i-d[0]:owner for i,owner in moving.items() if d[0]<=i<d[0]+d[2]},size)
                if not ix:continue
                region=None
                if selected and not d[5]&4:
                    # A draw moves as one unit; splitting its islands between
                    # pages would increase the very submissions we are removing.
                    for used in [set(ix)]:
                        ids=sorted(used);uv=np.array([vertices[d[0]+i][:2] for i in ids])
                        # Large faces and repeating strips keep their original
                        # binding. Copying them to standalone pages saves no
                        # submissions and increases the resident texture bank.
                        shape=np.ceil((uv.max(axis=0)-uv.min(axis=0))*textures[d[4]].shape[1::-1])+6
                        if max(shape)>128 or np.prod(shape)>8192:continue
                        # These sign crops reach at most one texture boundary on
                        # each clamped axis. The authored long trim repeats U.
                        # Evaluate U and V separately so its short V still clamps.
                        contained=(uv.min(axis=0)>=-1/32)&(uv.max(axis=0)<=1+1/32)
                        clamp_mask=2*int(contained[0])+int(contained[1])
                        picture,mapped,detail=crop_texture(textures[d[4]],uv,clamp_mask=clamp_mask)
                        region=(picture,ids,mapped)
                        regions.append(dict(texture=d[4],**detail))
                packets.append([d,[i+d[0] for i in ix],region])
            # Keep each adjacent, equal-state run on one lossless T8 page.
            # Copying a tiny region onto two pages is cheaper than forcing
            # later runs back to its first page and adding texture/draw calls.
            # Do not reorder any triangles, including transparent triangles.
            at=0
            while at<len(packets):
                d,ix,region=packets[at]
                if region is None:at+=1;continue
                end=at+1;images=[region[0]]
                while end<len(packets):
                    nd,ni,nr=packets[end]
                    if nr is None or nd[5]!=d[5] or not atlas.fits(images+[nr[0]]):break
                    images.append(nr[0]);end+=1
                locations=atlas.add_run(images)
                for (nd,ni,nr),(page,x,y,ww,hh) in zip(packets[at:end],locations):
                    for i,q in zip(nr[1],nr[2]):
                        key=nd[0]+i;value=(page,float(q[0]+x),float(q[1]+y))
                        assert key not in uv_rewrites or uv_rewrites[key]==value
                        uv_rewrites[key]=value
                    nd[4]=page|0x8000
                at=end
            # Consecutive equal states retain the exact authored triangle order.
            merged=[]
            for d,ix,region in packets:
                first,last=min(ix),max(ix)+1
                if selected and merged and merged[-1][0][4:6]==d[4:6] and max(last,max(merged[-1][1])+1)-min(first,min(merged[-1][1]))<=512:
                    q,qi=merged[-1];qi.extend(ix)
                    for k in range(3):
                        lo=min(q[6+k]-q[9+k],d[6+k]-d[9+k]);hi=max(q[6+k]+q[9+k],d[6+k]+d[9+k]);q[6+k]=(lo+hi)/2;q[9+k]=(hi-lo)/2+.02
                else:merged.append([d,ix])
            for d,ix in merged:
                first,last=min(ix),max(ix)+1
                d[0],d[1],d[2],d[3]=first,len(new_indices),last-first,len(ix)
                new_indices.extend(i-first for i in ix);new_draws.append(d)
        s[3]=len(new_draws);s[4],s[5]=len(new_updates),len(active);new_updates.extend(active)
        for index,(page,x,y) in uv_rewrites.items():new_page_vertices[index]=(page,x,y)
        report.append(dict(slot=si,placement=si//2,type=types[placements[si//2][0]][0],far=bool(si&1),changed=selected,
            triangles_before=before_triangles,triangles_after=sum(d[3]//3 for d in new_draws[begin:]),
            draws_before=old_pass[2]-old_pass[0],draws_after=s[3]-begin,
            animated_vertices_before=sum(batches[b][2] for b,v in old_updates),animated_vertices_after=sum(batches[b][2] for b,v in active),
            frozen_trim=frozen,regions=regions))
    pages=atlas.finish()
    assert len(pages)<=16, 'Prepared sign texture-page limit exceeded'
    for i,(page,x,y) in new_page_vertices.items():vertices[i][0]=x/pages[page].width;vertices[i][1]=y/pages[page].height
    sections=[b''.join(S.pack(*s) for s in slots),b''.join(D.pack(*d) for d in new_draws),
        b''.join(struct.pack('<2I',*u) for u in new_updates),b''.join(V.pack(*v) for v in vertices),
        struct.pack('<%dH'%len(new_indices),*new_indices),image[h[17]:h[17]+h[10]*40],image[h[18]:h[18]+h[11]*4]]
    h[1]=3;h[6]=len(new_draws);h[7]=len(new_updates);h[9]=len(new_indices);out=bytearray(80)
    for i,data in enumerate(sections):h[12+i]=len(out);out.extend(data);out.extend(bytes((-len(out))%16))
    texture_offset=len(out);out.extend(bytes(16*len(pages)));out.extend(bytes((-len(out))%64));quality=[]
    for i,page in enumerate(pages):
        encoded,q=indexed(page);quality.append(q);at=len(out);out.extend(encoded);out.extend(bytes((-len(out))%64))
        struct.pack_into('<4H2I',out,texture_offset+i*16,page.width,page.height,0,0,at,at+1024)
    out.extend(struct.pack('<4I',0x31545047,len(pages),texture_offset,1))
    h[2],h[4]=len(out),0;H.pack_into(out,0,*h)
    checksum=2166136261
    for x in out:checksum=((checksum^x)*16777619)&0xffffffff
    struct.pack_into('<I',out,16,checksum)
    assert len(out)<=2*1024*1024, (len(out),len(pages),[(p.width,p.height) for p in pages])
    return bytes(out),dict(slots=report,atlases=quality,atlas_bytes=sum(1024+p.width*p.height for p in pages),
        atlas_policy='adjacent equal-state runs, lossless T8, duplicated small regions allowed, triangle order retained'),pages


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--assets',type=Path,required=True);p.add_argument('--cache',type=Path,required=True);p.add_argument('--poses',type=Path,required=True);p.add_argument('--out',type=Path,required=True);args=p.parse_args()
    image,report,pages=prepare(args.cache.read_bytes(),(args.assets/'grind_signs.jgc').read_bytes(),(args.assets/'grind_signs.bin').read_bytes(),pose_bank(args.poses.read_bytes()))
    args.out.parent.mkdir(parents=True,exist_ok=True);args.out.write_bytes(image);args.out.with_suffix('.report.json').write_text(json.dumps(report,indent=2)+'\n')
    for i,page in enumerate(pages):page.save(args.out.with_name(f'far-sign-atlas-{i}.png'))
    for r in report['slots']:
        if r['changed']:print('place',r['placement'],'type',r['type'],'tri',r['triangles_before'],'->',r['triangles_after'],'draw',r['draws_before'],'->',r['draws_after'],'animated vertices',r['animated_vertices_before'],'->',r['animated_vertices_after'])
    print('atlas pages',len(pages),'bytes',report['atlas_bytes'],'cache bytes',len(image))

if __name__=='__main__':main()
