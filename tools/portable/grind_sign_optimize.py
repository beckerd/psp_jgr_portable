"""Computer-only far-sign topology cleanup and opaque material consolidation.

The original near meshes, vertex data, animation updates, colors, textures and
transparent draw order are retained. Planar tessellation is removed only when
its boundary and interpolated UV/color field can be preserved. Components containing holes or vertices with different animation owners keep
their original topology.
"""
import math
import struct
from collections import Counter

H = struct.Struct('<19I')
S = struct.Struct('<7I6f')
D = struct.Struct('<2I4H6f')
V = struct.Struct('<2fI3f')


def sub(a, b): return tuple(x-y for x, y in zip(a, b))
def dot(a, b): return sum(x*y for x, y in zip(a, b))
def cross(a, b): return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def planar_indices(vertices, indices, moving, texture_size):
    """Retriangulate convex, coplanar components; fail open on ambiguity."""
    points = [v[3:6] for v in vertices]
    triangles = [tuple(indices[i:i+3]) for i in range(0, len(indices), 3)]
    triangles = [t for t in triangles if
        len({moving.get(i,-1) for i in t}) > 1 or
        dot(cross(sub(points[t[1]],points[t[0]]),sub(points[t[2]],points[t[0]])),cross(sub(points[t[1]],points[t[0]]),sub(points[t[2]],points[t[0]]))) > 1e-12]
    edges = {}
    for t, tri in enumerate(triangles):
        for i in range(3): edges.setdefault(tuple(sorted((tri[i], tri[(i+1)%3]))), []).append(t)
    visited, result = set(), []
    for start in range(len(triangles)):
        if start in visited: continue
        stack, component = [start], []
        while stack:
            t = stack.pop()
            if t in visited: continue
            visited.add(t); component.append(t)
            for i in range(3):
                e = tuple(sorted((triangles[t][i], triangles[t][(i+1)%3])))
                stack.extend(n for n in edges[e] if n not in visited)
        original = [x for t in sorted(component) for x in triangles[t]]
        if max(component)-min(component)+1 != len(component):
            return list(indices)  # retain interleaved component ordering
        used = set(original)
        if len(component) < 3 or len({moving.get(i,-1) for i in used}) > 1:
            result.extend(original); continue
        a, b, c = max((triangles[t] for t in component), key=lambda q: dot(cross(sub(points[q[1]], points[q[0]]), sub(points[q[2]], points[q[0]])), cross(sub(points[q[1]], points[q[0]]), sub(points[q[2]], points[q[0]]))))
        origin, u, v = points[a], sub(points[b], points[a]), sub(points[c], points[a])
        normal = cross(u, v); nn = dot(normal, normal)
        if nn < 1e-12:
            # Only a static, geometrically empty component can disappear.
            continue
        uu, uv, vv = dot(u, u), dot(u, v), dot(v, v)
        det = uu*vv-uv*uv
        if det <= 0:
            result.extend(original); continue
        def attrs(i): return (*vertices[i][:2], *((vertices[i][2] >> k) & 255 for k in (0, 8, 16, 24)))
        aa, ab, ac = attrs(a), attrs(b), attrs(c)
        valid = True
        for i in used:
            p = sub(points[i], origin)
            if abs(dot(normal, p)) > math.sqrt(nn)*.002: valid = False; break
            x = (dot(p,u)*vv-dot(p,v)*uv)/det; y = (dot(p,v)*uu-dot(p,u)*uv)/det
            actual = attrs(i); predicted = tuple(aa[k]+x*(ab[k]-aa[k])+y*(ac[k]-aa[k]) for k in range(6))
            limits = (1/texture_size[0]+1e-6, 1/texture_size[1]+1e-6, 1.01, 1.01, 1.01, 1.01)
            if any(abs(actual[k]-predicted[k]) > limits[k] for k in range(6)): valid = False; break
        counts = Counter(tuple(sorted((triangles[t][i], triangles[t][(i+1)%3]))) for t in component for i in range(3))
        boundary = [(triangles[t][i], triangles[t][(i+1)%3]) for t in component for i in range(3) if counts[tuple(sorted((triangles[t][i], triangles[t][(i+1)%3])))] == 1]
        successor = dict(boundary)
        if not valid or len(successor) != len(boundary) or not boundary or any(n > 2 for n in counts.values()):
            result.extend(original); continue
        loop = [boundary[0][0]]
        while successor.get(loop[-1]) not in loop and successor.get(loop[-1]) is not None: loop.append(successor[loop[-1]])
        if len(loop) != len(boundary) or successor.get(loop[-1]) != loop[0]:
            result.extend(original); continue  # multiple boundaries / holes
        changed = True
        while changed and len(loop) > 3:
            changed = False
            for j, i in enumerate(loop):
                p, q, r = points[loop[j-1]], points[i], points[loop[(j+1)%len(loop)]]
                e, f = sub(q,p), sub(r,q)
                if dot(e,f) >= 0 and dot(cross(e,f),cross(e,f)) <= 1e-10*max(1,dot(e,e)*dot(f,f)):
                    loop.pop(j); changed = True; break
        # Keep winding and convexity; no fan through a concavity.
        if any(dot(cross(sub(points[loop[(j+1)%len(loop)]],points[i]),sub(points[loop[(j+2)%len(loop)]],points[loop[(j+1)%len(loop)]])),normal) < -1e-6 for j,i in enumerate(loop)):
            result.extend(original); continue
        fresh = [x for j in range(1,len(loop)-1) for x in (loop[0],loop[j],loop[j+1])]
        result.extend(fresh if len(fresh) < len(original) else original)
    return result


def optimize(image, jgc):
    h = list(H.unpack_from(image)); assert h[0:2] == [0x31505347, 2]
    ch = struct.unpack_from('<4s17I', jgc)
    slots = [list(S.unpack_from(image,h[12]+i*S.size)) for i in range(h[5])]
    draws = [list(D.unpack_from(image,h[13]+i*D.size)) for i in range(h[6])]
    vertices = [V.unpack_from(image,h[15]+i*V.size) for i in range(h[8])]
    indices = struct.unpack_from('<%dH'%h[9],image,h[16])
    batches = []
    for bone in range(ch[2]):
        first,count = struct.unpack_from('<2I',jgc,ch[9]+bone*48+40)
        for bi in range(first,first+count):
            batch = struct.unpack_from('<2I4H',jgc,ch[10]+bi*16)
            if not batch[5]&2048: batches.append(batch)
    assert len(batches) == h[11]
    moving = {}
    for i in range(h[7]):
        batch, first = struct.unpack_from('<2I',image,h[14]+i*8)
        source = batches[batch]
        for k in range(source[2]):
            moving[first+k] = struct.unpack_from('<H',jgc,ch[11]+(source[0]+k)*40+24)[0]
    final_draws, final_indices, report = [], [], []
    for si,s in enumerate(slots):
        if s[0] == 0xffffffff: continue
        before_draws=s[3]-s[1]; begin = len(final_draws); before_tris = sum(d[3]//3 for d in draws[s[1]:s[3]])
        for pass_id in range(2):
            group = []
            for old in draws[s[1+pass_id]:s[2+pass_id]]:
                d = old.copy(); ix = list(indices[d[1]:d[1]+d[3]])
                if si&1:
                    size = struct.unpack_from('<2H',jgc,ch[13]+d[4]*16)
                    ix = planar_indices(vertices[d[0]:d[0]+d[2]],ix,{i-d[0]:owner for i,owner in moving.items() if d[0]<=i<d[0]+d[2]},size)
                if not ix: continue
                target = None
                if si&1 and not pass_id:
                    # Opaque depth-writing pieces use the same material; alpha
                    # layers keep authored order. Vertex/update offsets never move.
                    for entry in group:
                        q = entry[0]
                        if q[4:6] == d[4:6] and max(q[0]+q[2],d[0]+d[2])-min(q[0],d[0]) <= 512:
                            target = entry; break
                if target is None: group.append([d,ix]); continue
                q, qi = target; first = min(q[0],d[0]); end = max(q[0]+q[2],d[0]+d[2])
                qi[:] = [i+q[0]-first for i in qi] + [i+d[0]-first for i in ix]
                lo = [min(q[6+k]-q[9+k],d[6+k]-d[9+k]) for k in range(3)]
                hi = [max(q[6+k]+q[9+k],d[6+k]+d[9+k]) for k in range(3)]
                q[0],q[2] = first,end-first
                for k in range(3): q[6+k]=(lo[k]+hi[k])/2; q[9+k]=(hi[k]-lo[k])/2+.02
            s[1+pass_id] = len(final_draws)
            for d,ix in group:
                d[1],d[3]=len(final_indices),len(ix); final_indices.extend(ix); final_draws.append(d)
        s[3] = len(final_draws)
        report.append(dict(slot=si,model=s[0],far=bool(si&1),triangles_before=before_tris,triangles_after=sum(d[3]//3 for d in final_draws[begin:]),draws_before=before_draws,draws_after=s[3]-begin))
    sections = [b''.join(S.pack(*s) for s in slots), b''.join(D.pack(*d) for d in final_draws), image[h[14]:h[14]+h[7]*8],image[h[15]:h[15]+h[8]*24],struct.pack('<%dH'%len(final_indices),*final_indices),image[h[17]:h[17]+h[10]*40],image[h[18]:h[18]+h[11]*4]]
    h[6],h[9]=len(final_draws),len(final_indices); out=bytearray(80)
    for i,data in enumerate(sections): h[12+i]=len(out);out.extend(data);out.extend(bytes((-len(out))%16))
    h[2],h[4]=len(out),0;H.pack_into(out,0,*h)
    checksum=2166136261
    for byte in out: checksum=((checksum^byte)*16777619)&0xffffffff
    struct.pack_into('<I',out,16,checksum)
    return bytes(out),report
