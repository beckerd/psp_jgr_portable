"""Computer-only composition of covered, parallel far-model surfaces.

Original nearby geometry and textures are inputs, never rewritten. A replacement
requires a complete opaque rectangular backing and all absorbed overlays inside
it. Nonstandard blend modes and live animated faces stay separate. Preparation
rasterizes fixed vertex colors; the game only submits ordinary indexed geometry.
"""
import math
from dataclasses import dataclass
import numpy as np
from PIL import Image

@dataclass
class Triangle:
    vertices: np.ndarray  # three rows of u,v,r,g,b,a,x,y,z
    texture: int
    flags: int
    source: tuple
    dynamic: bool = False
    clamp_mask: int = 0


def plane(triangle):
    p = triangle.vertices[:,6:9]
    n = np.cross(p[1]-p[0],p[2]-p[0]); length = np.linalg.norm(n)
    if length < 1e-7: return None
    n /= length
    return n,float(p[0]@n)


def signed_area(p):
    return .5*sum(p[i][0]*p[(i+1)%len(p)][1]-p[i][1]*p[(i+1)%len(p)][0] for i in range(len(p)))


def split(poly, a, b):
    inside,outside=[],[]
    for i,p in enumerate(poly):
        q=poly[(i+1)%len(poly)]
        dp=(b[0]-a[0])*(p[1]-a[1])-(b[1]-a[1])*(p[0]-a[0])
        dq=(b[0]-a[0])*(q[1]-a[1])-(b[1]-a[1])*(q[0]-a[0])
        (inside if dp>=0 else outside).append(p)
        if (dp>=0)!=(dq>=0):
            t=dp/(dp-dq);r=(p[0]+t*(q[0]-p[0]),p[1]+t*(q[1]-p[1]))
            inside.append(r);outside.append(r)
    return inside,outside


def uncovered_polygons(rect, triangles):
    """Subtract convex triangles geometrically, not a pixel coverage guess."""
    remaining=[rect]
    for tri in triangles:
        t=list(map(tuple,tri))
        if signed_area(t)<0:t.reverse()
        fresh=[]
        for poly in remaining:
            inner=poly
            for j,a in enumerate(t):
                inner,outer=split(inner,a,t[(j+1)%3])
                if len(outer)>=3 and abs(signed_area(outer))>1e-8:fresh.append(outer)
                if len(inner)<3:break
        remaining=fresh
        if len(remaining)>256:return [rect]
    return remaining


def uncovered_area(rect,triangles):
    return sum(abs(signed_area(p)) for p in uncovered_polygons(rect,triangles))


def city_clamp_mask(uv, texture):
    """Match the runtime's audited Grind city UV bounds before baking a surface."""
    if texture == 131:
        return 3
    limits = (.125, .031373) if texture == 14 else (.0156863, .125) if texture == 116 else (.125, .125)
    extent = np.maximum(-uv.min(axis=0), uv.max(axis=0)-1.)
    u, v = extent <= limits
    return 2*int(u) + int(v)


def sampler(image, uv, clamp_mask=0):
    h,w=image.shape[:2]
    p=uv*np.array([w,h])-.5;lo=np.floor(p).astype(np.int64);a=p-lo
    def address(p, size, clamped):
        return p.clip(0,size-1) if clamped else p%size
    x=address(lo[:,0],w,clamp_mask&2);xx=address(lo[:,0]+1,w,clamp_mask&2)
    y=address(lo[:,1],h,clamp_mask&1);yy=address(lo[:,1]+1,h,clamp_mask&1)
    return (image[y,x]*(1-a[:,0,None])*(1-a[:,1,None])+
            image[y,xx]*a[:,0,None]*(1-a[:,1,None])+
            image[yy,x]*(1-a[:,0,None])*a[:,1,None]+
            image[yy,xx]*a[:,0,None]*a[:,1,None])


def raster(triangles, textures, u, v, n, bounds, width, height, supersample=2, alpha_cutoff=0):
    lo,hi=bounds
    w,h=(width-4)*supersample,(height-4)*supersample
    xx,yy=np.meshgrid(lo[0]+(np.arange(w)+.5)*(hi[0]-lo[0])/w,
                      lo[1]+(np.arange(h)+.5)*(hi[1]-lo[1])/h)
    points=np.stack((xx,yy),axis=-1);out=np.zeros((h,w,4),dtype=np.float64);depth=np.full((h,w),-np.inf)
    filled=False
    def fill_edges():
        nonlocal out,depth
        known=np.isfinite(depth)
        for _ in range(16):
            if known.all():return
            previous=known.copy()
            for dy,dx in [(0,1),(0,-1),(1,0),(-1,0)]:
                source=np.roll(previous,(dy,dx),(0,1));target=~known & source
                if dy>0:target[:dy]=False
                if dy<0:target[dy:]=False
                if dx>0:target[:,:dx]=False
                if dx<0:target[:,dx:]=False
                out[target]=np.roll(out,(dy,dx),(0,1))[target]
                depth[target]=np.roll(depth,(dy,dx),(0,1))[target]
                known|=target
        if not known.all():raise ValueError('Backing gap exceeds edge adjustment')
    for t in triangles:
        if t.flags&1 and not filled:fill_edges();filled=True
        p=t.vertices[:,6:9];xy=np.column_stack((p@u,p@v));z=p@n
        a,b,c=xy;d=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
        if abs(d)<1e-10:continue
        aa=((b[1]-c[1])*(xx-c[0])+(c[0]-b[0])*(yy-c[1]))/d
        bb=((c[1]-a[1])*(xx-c[0])+(a[0]-c[0])*(yy-c[1]))/d
        cc=1-aa-bb;zz=aa*z[0]+bb*z[1]+cc*z[2]
        # Strict top-left edge ownership prevents alpha being blended twice
        # on a pair's shared diagonal. Edge orientation follows positive area.
        bary=[aa,bb,cc];mask=np.ones((h,w),bool)
        for k,bc in enumerate(bary):
            e0,e1=xy[(k+1)%3],xy[(k+2)%3]
            if d<0:e0,e1=e1,e0
            edge=e1-e0;closed=edge[1]>0 or (abs(edge[1])<1e-12 and edge[0]<0)
            mask&=(bc>1e-9) | ((bc>=-1e-9) & closed)
        mask&=zz>=depth-.002
        if not mask.any():continue
        weights=np.stack((aa[mask],bb[mask],cc[mask]),axis=1)
        assert np.isfinite(weights).all() and np.max(np.abs(weights))<1.00001
        color=np.sum(weights[:,:,None]*t.vertices[None,:,2:6],axis=1)
        uv=np.sum(weights[:,:,None]*t.vertices[None,:,:2],axis=1)
        rgba=color if t.flags&4 else sampler(textures[t.texture],uv,t.clamp_mask)*color/255
        assert np.isfinite(rgba).all()
        if t.flags&1:
            alpha=rgba[:,3,None]/255
            if alpha_cutoff:alpha=np.where(np.rint(rgba[:,3,None])>alpha_cutoff,alpha,0.)
            out[mask]=rgba*alpha+out[mask]*(1-alpha)
        else:
            out[mask]=rgba;depth[mask]=zz[mask]
    if not filled:fill_edges()
    image=Image.fromarray(np.uint8(np.clip(np.rint(out),0,255)),'RGBA')
    image=image.resize((width-4,height-4),Image.Resampling.LANCZOS)
    return Image.fromarray(np.pad(np.asarray(image),((2,2),(2,2),(0,0)),mode='edge'),'RGBA')


def compose(triangles,textures,*,tolerance=.3,edge_tolerance=.002,pixels_per_unit=1.0,max_size=256,blend='sign'):
    """Return accepted fixed surfaces and source IDs to remove.

    Each output is a static rectangle. All animated triangles are excluded;
    callers may explicitly freeze selected decorative owners before this pass.
    Bounds/coverage are derived from the original local geometry, not a camera.
    """
    candidates=[]
    for t in triangles:
        if t.dynamic:continue
        if blend=='sign' and t.flags&1:
            src,dst=(((t.flags>>5)&7,(t.flags>>8)&7) if t.flags&16 else (4,5))
            if (src,dst)!=(4,5):continue
        pl=plane(t)
        if pl is None:continue
        n,d=pl
        group=next((g for g in candidates if n@g['n']>1-1e-7 and abs(d-g['d'])<=tolerance),None)
        if group is None:
            group=dict(n=n,d=d,triangles=[]);candidates.append(group)
        group['triangles'].append(t)
    outputs=[];removed=set()
    for group in candidates:
        ts=group['triangles'];opaque=[t for t in ts if not t.flags&1]
        if not opaque or len({t.source[0] for t in ts})<2:continue
        n=group['n'];axis=np.array([0.,1.,0.]) if abs(n[1])<.9 else np.array([1.,0.,0.])
        u=np.cross(axis,n);u/=np.linalg.norm(u);v=np.cross(n,u)
        base=np.concatenate([t.vertices[:,6:9] for t in opaque]);xy=np.column_stack((base@u,base@v))
        lo,hi=xy.min(axis=0),xy.max(axis=0);extent=hi-lo;area=float(np.prod(extent))
        if area<1 or min(extent)<.1:continue
        rect=[tuple(lo),(hi[0],lo[1]),tuple(hi),(lo[0],hi[1])]
        projected=[np.column_stack((t.vertices[:,6:9]@u,t.vertices[:,6:9]@v)) for t in opaque]
        missing=uncovered_polygons(rect,projected)
        # A small authored edge mismatch is allowed. Interior holes, even
        # narrow ones, are never filled by the replacement rectangle.
        if any(not any(np.max(np.array(p)[:,k])-lo[k]<=edge_tolerance or
                       hi[k]-np.min(np.array(p)[:,k])<=edge_tolerance for k in range(2))
               for p in missing if abs(signed_area(p))>area*1e-6):continue
        selected=[]
        for t in ts:
            p=t.vertices[:,6:9];q=np.column_stack((p@u,p@v))
            if np.all(q>=lo-edge_tolerance) and np.all(q<=hi+edge_tolerance):selected.append(t)
        if len(selected)<4 or len({t.source[0] for t in selected})<2:continue
        points=np.concatenate([t.vertices[:,6:9] for t in selected]);xy=np.column_stack((points@u,points@v))
        lo,hi=xy.min(axis=0),xy.max(axis=0);extent=hi-lo
        rect=[tuple(lo),(hi[0],lo[1]),tuple(hi),(lo[0],hi[1])]
        # Same opaque raster/triangle order followed by authored alpha order.
        selected=sorted(selected,key=lambda t:(bool(t.flags&1),t.source))
        def size(length,minimum):
            return min(max_size,max(minimum,2**math.ceil(math.log2(max(1,length*pixels_per_unit+4)))))
        width,height=size(extent[0],16),size(extent[1],8)
        picture=raster(selected,textures,u,v,n,(lo,hi),width,height)
        # Pick the nearest absorbed plane. No replacement extends beyond
        # the original rectangle, and the offset is bounded by tolerance.
        front=max(float(p@n) for t in selected for p in t.vertices[:,6:9])
        positions=[u*x+v*y+n*front for x,y in rect]
        uv=[(2/width,2/height),(1-2/width,2/height),(1-2/width,1-2/height),(2/width,1-2/height)]
        vertices=[(*st,255,255,255,255,*p) for st,p in zip(uv,positions)]
        out=dict(vertices=vertices,indices=[0,1,2,0,2,3],image=picture,sources=[t.source for t in selected],
                 before_triangles=len(selected),flags=2 if any(t.flags&2 for t in selected) else 0,
                 world_extent=extent.tolist(),normal=n.tolist())
        outputs.append(out);removed.update(out['sources'])
    return outputs,removed


def retain_opaque_backing(surface, triangles, max_shift=2.):
    """Use an exact source backing quad, preserving offline occluder proofs.

    Compositing onto a reconstructed front plane breaks exact near/far patch
    identities and can displace useful occluders from the bounded runtime bank.
    Admit only a two-triangle, four-corner opaque backing. Assign each baked
    corner to one source corner within the existing far-surface error bound;
    retain the source diagonal and winding. No occlusion metadata is copied.
    """
    sources=set(surface['sources'])
    opaque=[t for t in triangles if t.source in sources and not t.flags&1]
    if len(opaque)!=2:return False
    corners=list(dict.fromkeys(tuple(p) for t in opaque for p in t.vertices[:,6:9]))
    if len(corners)!=4:return False
    mapping={};maximum=0.
    for i,vertex in enumerate(surface['vertices']):
        distances=[float(np.linalg.norm(np.array(c)-vertex[6:9])) for c in corners]
        selected=int(np.argmin(distances))
        if selected in mapping or distances[selected]>max_shift:return False
        mapping[selected]=i;maximum=max(maximum,distances[selected])
    for source,i in mapping.items():
        vertex=list(surface['vertices'][i]);vertex[6:9]=corners[source];surface['vertices'][i]=vertex
    surface['indices']=[mapping[corners.index(tuple(p))] for t in opaque for p in t.vertices[:,6:9]]
    surface['backing_preserved']=True;surface['backing_adjustment']=maximum
    return True


def split_attributes(poly, a, b, u, v):
    """Split attributed vertices by a projected half-plane, keeping both sides."""
    inside,outside=[],[]
    def distance(p):
        x,y=p[6:9]@u,p[6:9]@v
        return (b[0]-a[0])*(y-a[1])-(b[1]-a[1])*(x-a[0])
    for i,p in enumerate(poly):
        q=poly[(i+1)%len(poly)];dp,dq=distance(p),distance(q)
        (inside if dp>=0 else outside).append(p)
        if (dp<0)!=(dq<0):
            r=p+(q-p)*(dp/(dp-dq));inside.append(r);outside.append(r)
    return inside,outside


def subtract_attributes(poly, boundary, u, v):
    """Partition one polygon into the part inside a convex boundary and outside."""
    boundary=list(boundary)
    if signed_area(boundary)<0:boundary.reverse()
    remaining=poly;outside=[]
    for i,a in enumerate(boundary):
        remaining,part=split_attributes(remaining,a,boundary[(i+1)%len(boundary)],u,v)
        if len(part)>=3:outside.append(part)
        if len(remaining)<3:break
    return remaining,outside


def compose_backed_layers(triangles,textures,*,backing_textures=(130,131,132),
                          overlay_textures=(39,41,90,34),tolerance=2.,max_size=128,pixels_per_unit=.5):
    """Bake covered portions of one alpha material onto each exact backing quad.

    The ordinary whole-plane pass cannot accept a window that extends beyond
    its backing, or a wall with another small opaque detail in front of it.
    Here geometric clipping retains those alpha fragments with interpolated
    original attributes. Every other opaque triangle remains unchanged. An
    earlier alpha layer also blocks baking, preserving alpha submission order.
    No interior opening is inferred from texture samples or filled with a quad.
    """
    outputs=[];used=set()
    def xy(poly,u,v):
        p=np.asarray(poly)[:,6:9];return np.column_stack((p@u,p@v))
    def triangulate(poly,original,u,v):
        out=[]
        for j in range(1,len(poly)-1):
            points=np.array([poly[0],poly[j],poly[j+1]])
            if abs(signed_area(xy(points,u,v)))>1e-7:
                out.append(Triangle(points,original.texture,original.flags,original.source,clamp_mask=original.clamp_mask))
        return out
    for first in triangles:
        if first.texture not in backing_textures or first.source[1]&1:continue
        pair=[t for t in triangles if t.source in
              (first.source,(first.source[0],first.source[1]+1))]
        if len(pair)!=2 or any(t.dynamic or t.flags&(1|4|16) or t.source in used for t in pair):continue
        pl=plane(first)
        if pl is None:continue
        n,d=pl;axis=np.array([0.,1.,0.]) if abs(n[1])<.9 else np.array([1.,0.,0.])
        u=np.cross(axis,n);u/=np.linalg.norm(u);v=np.cross(n,u)
        points=np.concatenate([t.vertices for t in pair]);projected=xy(points,u,v)
        lo,hi=projected.min(axis=0),projected.max(axis=0);extent=hi-lo
        area=float(np.prod(extent))
        if area<1 or min(extent)<.1:continue
        rect=[tuple(lo),(hi[0],lo[1]),tuple(hi),(lo[0],hi[1])]
        if uncovered_area(rect,[xy(t.vertices,u,v) for t in pair])>area*1e-6:continue
        candidates={}
        for t in triangles:
            if (t.dynamic or not t.flags&1 or t.flags&(4|16) or (first.flags^t.flags)&2 or
                    t.texture not in overlay_textures or t.source in used):continue
            p=plane(t)
            if p is None or n@p[0]<1-1e-7 or not -.002<=p[1]-d<=tolerance:continue
            q=xy(t.vertices,u,v)
            if np.any(q.max(axis=0)<=lo) or np.any(q.min(axis=0)>=hi):continue
            candidates.setdefault(t.source[0],[]).append(t)
        # One material at a time makes retained alpha ordering explicit.
        for batch,overlays in sorted(candidates.items()):
            baked=[];remainders=[];sources=[];saved_area=0.;roundoff_area=0.
            for t in overlays:
                inner,remaining=subtract_attributes(list(t.vertices),rect,u,v)
                pieces=[inner] if len(inner)>=3 else []
                front=max(t.vertices[:,6:9]@n)
                for other in triangles:
                    if other.source in {x.source for x in pair} or other.source[0]==batch:continue
                    if other.flags&1 and other.source>t.source:continue
                    depths=other.vertices[:,6:9]@n
                    if depths.max()<d-.002 or depths.min()>front+.002:continue
                    boundary=xy(other.vertices,u,v)
                    if abs(signed_area(boundary))<1e-7:continue
                    fresh=[]
                    for poly in pieces:
                        retained,parts=subtract_attributes(poly,boundary,u,v)
                        if len(retained)>=3:remaining.append(retained)
                        fresh.extend(parts)
                    pieces=fresh
                    if not pieces:break
                painted=[q for p in pieces for q in triangulate(p,t,u,v)]
                if not painted:continue
                sources.append(t.source);baked.extend(painted)
                saved_area+=sum(abs(signed_area(xy(q.vertices,u,v))) for q in painted)
                for q in (q for p in remaining for q in triangulate(p,t,u,v)):
                    a=abs(signed_area(xy(q.vertices,u,v)))
                    # Float-authored coplanar edges can create micron-wide
                    # slivers. Their bounded area is reported, never hidden.
                    if a<.01:roundoff_area+=a
                    else:remainders.append(q)
            if saved_area<1:continue
            def size(length,minimum):
                return min(max_size,max(minimum,2**math.ceil(math.log2(max(1,length*pixels_per_unit+4)))))
            width,height=size(extent[0],16),size(extent[1],8)
            image=raster(pair+sorted(baked,key=lambda t:t.source),textures,u,v,n,(lo,hi),width,height,
                         alpha_cutoff=0x20)
            positions=[u*x+v*y+n*d for x,y in rect]
            uv=[(2/width,2/height),(1-2/width,2/height),(1-2/width,1-2/height),(2/width,1-2/height)]
            out=dict(vertices=[(*st,255,255,255,255,*p) for st,p in zip(uv,positions)],
                     indices=[0,1,2,0,2,3],image=image,
                     sources=[t.source for t in pair]+sources,
                     before_triangles=2+len(sources),flags=2 if any(t.flags&2 for t in pair+overlays) else 0,
                     world_extent=extent.tolist(),normal=n.tolist(),covered_alpha_area=saved_area,
                     retained=[dict(source=t.source,vertices=t.vertices.tolist()) for t in remainders],
                     clipped_alpha=True,discarded_roundoff_area=roundoff_area)
            if not retain_opaque_backing(out,pair+overlays,max_shift=.01):continue
            outputs.append(out);used.update(out['sources']);break
    return outputs,used
