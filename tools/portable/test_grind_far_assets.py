"""Far-cache fidelity boundaries and corruption handling, on host fixtures."""
import json,os,struct,sys,tempfile,unittest,subprocess,shutil,zlib
from pathlib import Path
import numpy as np
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parent))
import grind_far_surfaces as surfaces
import grind_far_atlas as atlas
import prepare_grind_far_city as city
import prepare_grind_far_signs as signs
import deploy_prepared as deploy

class GrindFarAssetsTests(unittest.TestCase):
    def test_palette_and_repeated_uv_region_are_lossless(self):
        texture=np.zeros((16,32,4),np.uint8)
        texture[:]=[220,90,10,255];texture[:,::2]=[12,210,40,64]
        uv=np.array([[-.25,.2],[1.3,.9]])
        image,mapped,detail=atlas.crop_texture(texture,uv)
        self.assertFalse(detail['resized'])
        packed=atlas.Atlas();page,x,y,w,h=packed.add(image);result=packed.finish()[page]
        payload,quality=atlas.indexed(result);self.assertEqual(quality['mean_error'],0)
        decoded=signs.texture_bank(struct.pack('<4H2I',result.width,result.height,0,0,16,1040)+payload,0,1)[0]
        rng=np.random.default_rng(17);samples=rng.uniform(uv[0],uv[1],(100,2))
        q=(samples-uv[0])/(uv[1]-uv[0])*(mapped[1]-mapped[0])+mapped[0]+[x,y]
        a=surfaces.sampler(texture.astype(float),samples);b=surfaces.sampler(decoded,q/[result.width,result.height])
        np.testing.assert_allclose(a,b,atol=1e-10)

    @staticmethod
    def rectangle(x0,x1,z,texture,flags,batch,dynamic=False):
        p=np.array([[0,0,255,255,255,255,x0,0,z],[1,0,255,255,255,255,x1,0,z],
                    [1,1,255,255,255,255,x1,10,z],[0,1,255,255,255,255,x0,10,z]],float)
        return [surfaces.Triangle(p[i],texture,flags,(batch,k),dynamic) for k,i in enumerate(([0,1,2],[0,2,3]))]

    def test_composition_requires_covered_static_normal_blend(self):
        textures=[np.full((16,16,4),[20,40,60,255],float),np.full((16,16,4),[100,0,0,128],float)]
        base=self.rectangle(0,10,0,0,0,0);window=self.rectangle(0,10,.1,1,1,1)
        outputs,gone=surfaces.compose(base+window,textures)
        self.assertEqual(len(outputs),1);self.assertEqual(len(gone),4)
        color=np.asarray(outputs[0]['image'])[8,8,:3]
        np.testing.assert_allclose(color,[60,20,30],atol=1)
        for t in window:t.dynamic=True
        self.assertFalse(surfaces.compose(base+window,textures)[0])
        window=self.rectangle(0,10,.1,1,1|16|(4<<5)|(1<<8),1)
        self.assertFalse(surfaces.compose(base+window,textures)[0])
        # Narrow interior opening must not become a solid wall.
        base=self.rectangle(0,4.5,0,0,0,0)+self.rectangle(5.5,10,0,0,0,0)
        for i,t in enumerate(base):t.source=(0,i)
        window=self.rectangle(0,10,.1,1,1,1)
        self.assertFalse(surfaces.compose(base+window,textures,edge_tolerance=2)[0])

    def test_new_composite_keeps_exact_backing_and_rejects_large_shift(self):
        textures=[np.full((16,16,4),[20,40,60,255],float),np.full((16,16,4),[100,0,0,128],float)]
        base=self.rectangle(0,10,0,0,0,0);window=self.rectangle(0,10,.1,1,1,1)
        outputs,_=surfaces.compose(base+window,textures)
        self.assertTrue(surfaces.retain_opaque_backing(outputs[0],base+window))
        result=outputs[0]
        actual=[tuple(result['vertices'][i][6:9]) for i in result['indices']]
        self.assertEqual(actual,[tuple(p) for t in base for p in t.vertices[:,6:9]])
        self.assertLessEqual(result['backing_adjustment'],2.)
        outputs,_=surfaces.compose(base+window,textures)
        self.assertFalse(surfaces.retain_opaque_backing(outputs[0],base+window,max_shift=.01))

    def test_partial_backing_keeps_uncovered_and_intervening_alpha(self):
        textures=[np.full((16,16,4),[20,40,60,255],float),np.full((16,16,4),[100,0,0,128],float)]
        base=self.rectangle(0,5,0,0,0,0)
        window=self.rectangle(0,10,.1,1,1,2)
        detail=self.rectangle(1,2,.05,0,0,1)
        outputs,_=surfaces.compose_backed_layers(base+detail+window,textures,
            backing_textures=(0,),overlay_textures=(1,),pixels_per_unit=4)
        self.assertEqual(len(outputs),1);p=outputs[0]
        self.assertTrue(p['backing_preserved']);self.assertAlmostEqual(p['covered_alpha_area'],40)
        def area(v):
            q=np.array(v)[:,6:9];return np.linalg.norm(np.cross(q[1]-q[0],q[2]-q[0]))/2
        self.assertAlmostEqual(sum(area(t['vertices']) for t in p['retained']),60)
        for t in p['retained']:
            q=np.array(t['vertices'])
            np.testing.assert_allclose(q[:,0],q[:,6]/10,atol=1e-10)
            np.testing.assert_allclose(q[:,1],q[:,7]/10,atol=1e-10)
            np.testing.assert_allclose(q[:,8],.1,atol=1e-10)
        self.assertEqual({tuple(t) for t in p['sources']},{(0,0),(0,1),(2,0),(2,1)})
        # Independent sample ownership: retained alpha covers precisely the
        # uncovered wall and the detail in front, with no doubled interiors.
        for x in np.arange(.125,10,.25):
            for y in np.arange(.125,10,.25):
                hits=0
                for t in p['retained']:
                    q=np.array(t['vertices'])[:,6:8];a,b,c=q
                    ab,ac=b-a,c-a;uv=np.linalg.solve(np.column_stack((ab,ac)),[x,y]-a)
                    hits+=bool(min(uv)>1e-8 and sum(uv)<1-1e-8)
                expected=x>5 or 1<x<2
                # Samples exactly on fan diagonals belong to an edge; move
                # the y sample slightly to avoid imposing a raster edge rule.
                if hits==0 and expected:
                    for t in p['retained']:
                        q=np.array(t['vertices'])[:,6:8];a,b,c=q
                        uv=np.linalg.solve(np.column_stack((b-a,c-a)),[x,y+1e-5]-a)
                        hits+=bool(min(uv)>0 and sum(uv)<1)
                self.assertEqual(hits,int(expected))
        image=np.asarray(p['image'])
        width,height=p['image'].size
        sample=lambda x:image[height//2,2+int(x/5*(width-4)),:3]
        np.testing.assert_allclose(sample(.5),[60,20,30],atol=2)
        np.testing.assert_allclose(sample(1.5),[20,40,60],atol=2)

    def test_backed_alpha_preserves_earlier_layers_and_requires_full_quad(self):
        textures=[np.full((16,16,4),[20,40,60,255],float),np.full((16,16,4),[100,0,0,128],float)]
        base=self.rectangle(0,10,0,0,0,0);window=self.rectangle(0,10,.1,1,1,2)
        earlier=self.rectangle(0,10,.05,1,1,1)
        options=dict(backing_textures=(0,),overlay_textures=(1,))
        self.assertFalse(surfaces.compose_backed_layers(base[:1]+window,textures,**options)[0])
        # It may bake the first layer, but must leave the later layer for
        # ordinary ordered alpha submission.
        outputs,_=surfaces.compose_backed_layers(base+earlier+window,textures,**options)
        self.assertEqual(len(outputs),1)
        self.assertEqual({x[0] for x in outputs[0]['sources']},{0,1})

    def test_backed_alpha_respects_coplanar_detail_cutoff_and_sidedness(self):
        textures=[np.full((16,16,4),[20,40,60,255],float),np.full((16,16,4),[240,0,0,32],float)]
        base=self.rectangle(0,10,0,0,0,0);window=self.rectangle(0,10,.1,1,1,2)
        detail=self.rectangle(2,5,0,0,0,1)
        options=dict(backing_textures=(0,),overlay_textures=(1,))
        outputs,_=surfaces.compose_backed_layers(base+detail+window,textures,**options)
        self.assertEqual(len(outputs),1)
        self.assertAlmostEqual(outputs[0]['covered_alpha_area'],70)
        np.testing.assert_array_equal(np.asarray(outputs[0]['image'])[8,8,:3],[20,40,60])
        for t in window:t.flags|=2
        self.assertFalse(surfaces.compose_backed_layers(base+window,textures,**options)[0])
        for t in window:t.flags=1
        base[1].dynamic=True
        self.assertFalse(surfaces.compose_backed_layers(base+window,textures,**options)[0])

    @unittest.skipUnless(os.environ.get('JGR_TEST_FAR_PACKAGE'),'Prepared far package not configured')
    def test_original_city_geometry_textures_and_material_order_preserved(self):
        work=Path(os.environ['JGR_TEST_FAR_PACKAGE']);assets=Path(os.environ['JGR_TEST_ASSETS'])
        old=(assets/'stage6.jgs').read_bytes();new=(work/'city/stage6.jgs').read_bytes();oh=city.H.unpack_from(old);nh=city.H.unpack_from(new)
        report=json.loads((work/'city/report.json').read_text())
        changed={o['object'] for o in report['objects']}
        baked={b['batch']:b for b in report.get('backing_shading',{}).get('batches',[])}
        for bi,item in baked.items():
            owner=city.O.unpack_from(new,nh[7]+32*item['object'])
            self.assertEqual(owner[6],2)
            self.assertLessEqual(owner[4],bi);self.assertLess(bi,owner[4]+owner[5])
            vo,io,nv,ni,texture,flags=city.B.unpack_from(new,nh[8]+bi*16)
            self.assertTrue(flags&4);self.assertEqual(texture,item['texture'])
            self.assertEqual(ni//3,item['triangles'])
            self.assertLessEqual(item['rms_error'],5);self.assertLessEqual(item['peak_error'],28)
            for i in range(nv):
                src=nh[9]+24*(item['source_vertex_offset']+i);dst=nh[9]+24*(vo+i)
                self.assertEqual(new[src:src+8]+new[src+11:src+24],new[dst:dst+8]+new[dst+11:dst+24])
        self.assertLessEqual(report['resident_texture_bytes'],report['texture_budget'])
        self.assertTrue(changed)
        for oi in changed:
            a=city.O.unpack_from(old,oh[7]+oi*32);b=city.O.unpack_from(new,nh[7]+oi*32)
            self.assertEqual(a[6],2);self.assertEqual(a[:3]+a[4:],b[:3]+b[4:]);self.assertGreaterEqual(b[3],a[3])
        for oi in range(oh[2]):
            if oi in changed:continue
            o=city.O.unpack_from(old,oh[7]+oi*32);self.assertEqual(o,city.O.unpack_from(new,nh[7]+oi*32))
            for bi in range(o[4],o[4]+o[5]):
                b=city.B.unpack_from(old,oh[8]+bi*16);actual=city.B.unpack_from(new,nh[8]+bi*16)
                if bi in baked:
                    self.assertEqual(b[0],baked[bi]['source_vertex_offset'])
                    self.assertEqual(b[1:5]+(b[5]|4,),actual[1:])
                else:
                    self.assertEqual(b,actual)
                self.assertEqual(old[oh[9]+b[0]*24:oh[9]+(b[0]+b[2])*24],new[nh[9]+b[0]*24:nh[9]+(b[0]+b[2])*24])
        for i in range(oh[1]):
            a=struct.unpack_from('<4H2I',old,oh[6]+i*16);b=struct.unpack_from('<4H2I',new,nh[6]+i*16)
            self.assertEqual(a[:4],b[:4]);self.assertEqual(old[a[4]:a[5]+a[0]*a[1]],new[b[4]:b[5]+b[0]*b[1]])
        # Preparation only appends payload. Every retained triangle keeps its
        # original attributes, and unabsorbed alpha triangles retain order.
        from collections import Counter
        removed={tuple(source) for p in report['surfaces'] for source in p['sources']}
        self.assertEqual(len(removed),sum(len(p['sources']) for p in report['surfaces']))
        for surface in report['surfaces']:
            if surface['record'] not in city.LEGACY_RECORDS:
                self.assertTrue(surface['backing_preserved']);self.assertLessEqual(surface['backing_adjustment'],2.)
            for bi,k in surface['sources']:
                owners=[o for o in report['objects'] if city.O.unpack_from(old,oh[7]+o['object']*32)[4]<=bi<sum(city.O.unpack_from(old,oh[7]+o['object']*32)[4:6])]
                self.assertEqual(len(owners),1);self.assertEqual(owners[0]['record'],surface['record'])
        retained={}
        for surface in report['surfaces']:
            for t in surface.get('retained',[]):retained.setdefault(tuple(t['source']),[]).append(t['vertices'])
        def packed_vertex(v):
            color=sum(int(round(v[2+k]))<<(8*k) for k in range(4))
            return city.V.pack(*v[:2],color,*v[6:9])
        def triangles(data,header,object_index,original):
            o=city.O.unpack_from(data,header[7]+object_index*32);opaque=[];alpha=[]
            for bi in range(o[4],o[4]+o[5]):
                b=city.B.unpack_from(data,header[8]+bi*16)
                if not original and b[4]>=oh[1]:continue
                vo,flags=b[0],b[5]
                if not original and bi in baked:
                    vo=baked[bi]['source_vertex_offset'];flags&=~4
                ix=struct.unpack_from('<%dH'%b[3],data,header[10]+b[1]*2)
                for k in range(0,len(ix),3):
                    if original and (bi,k//3) in removed:
                        for t in retained.get((bi,k//3),[]):
                            (alpha if flags&1 else opaque).append((b[4],flags,tuple(packed_vertex(v) for v in t)))
                        continue
                    packet=(b[4],flags,tuple(data[header[9]+(vo+i)*24:header[9]+(vo+i+1)*24] for i in ix[k:k+3]))
                    (alpha if flags&1 else opaque).append(packet)
            return Counter(opaque),alpha
        for oi in changed:self.assertEqual(triangles(old,oh,oi,True),triangles(new,nh,oi,False))
        for surface in report['surfaces']:
            if not surface['backing_preserved']:continue
            expected=[]
            for bi,k in surface['sources']:
                b=city.B.unpack_from(old,oh[8]+bi*16)
                if b[5]&1:continue
                ix=struct.unpack_from('<3H',old,oh[10]+(b[1]+k*3)*2)
                expected.append(tuple(old[oh[9]+(b[0]+i)*24+12:oh[9]+(b[0]+i+1)*24] for i in ix))
            o=city.O.unpack_from(new,nh[7]+surface['owner']*32);actual=[]
            for bi in range(o[4],o[4]+o[5]):
                b=city.B.unpack_from(new,nh[8]+bi*16)
                if b[4]<oh[1]:continue
                ix=struct.unpack_from('<%dH'%b[3],new,nh[10]+b[1]*2)
                for k in range(0,len(ix),3):actual.append(tuple(new[nh[9]+(b[0]+i)*24+12:nh[9]+(b[0]+i+1)*24] for i in ix[k:k+3]))
            self.assertFalse(Counter(expected)-Counter(actual))

        original_jrs=(assets/'stage6.jrs').read_bytes();new_jrs=(work/'city/stage6.jrs').read_bytes()
        self.assertEqual(original_jrs[:28]+original_jrs[32:],new_jrs[:28]+new_jrs[32:])
        # Old mip plans/payload remain byte-exact; new facade chains append.
        m=(assets/'stage6.jgm').read_bytes();n=(work/'city/stage6.jgm').read_bytes();mh=struct.unpack_from('<8I',m);nn=struct.unpack_from('<8I',n)
        self.assertEqual(m[32:mh[5]],n[32:32+mh[2]*8]);self.assertEqual(m[mh[6]:],n[nn[6]:nn[6]+mh[4]])

    @unittest.skipUnless(os.environ.get('JGR_TEST_FAR_PACKAGE') and os.environ.get('JGR_TEST_CITY_REFERENCE'), 'Prepared city and prior optimized reference required')
    def test_expansion_keeps_original_occluders_and_cell_candidates(self):
        old=(Path(os.environ['JGR_TEST_CITY_REFERENCE'])/'stage6.jvo').read_bytes()
        new=(Path(os.environ['JGR_TEST_FAR_PACKAGE'])/'city/stage6.jvo').read_bytes()
        a=struct.unpack_from('<4s8I',old);b=struct.unpack_from('<4s8I',new)
        self.assertEqual(a[:3]+a[4:],b[:3]+b[4:])
        start=36+a[1]*24;end=start+a[2]*80+a[6]*a[7]*128
        self.assertEqual(old[start:end],new[start:end])

    @unittest.skipUnless(os.environ.get('JGR_TEST_FAR_PACKAGE'),'Prepared far package not configured')
    def test_clipped_facades_partition_original_alpha_and_keep_approved_surfaces(self):
        work=Path(os.environ['JGR_TEST_FAR_PACKAGE']);assets=Path(os.environ['JGR_TEST_ASSETS'])
        original=(assets/'stage6.jgs').read_bytes();h=city.H.unpack_from(original)
        report=json.loads((work/'city/report.json').read_text());count=0
        def source_triangle(source):
            bi,k=source;b=city.B.unpack_from(original,h[8]+bi*16)
            indices=struct.unpack_from('<3H',original,h[10]+(b[1]+k*3)*2)
            return np.array([city.attrs(city.V.unpack_from(original,h[9]+(b[0]+i)*24)) for i in indices])
        def area(v):
            p=np.array(v)[:,6:9];return float(np.linalg.norm(np.cross(p[1]-p[0],p[2]-p[0]))/2)
        for surface in report['surfaces']:
            if not surface.get('clipped_alpha'):continue
            count+=1;total=0.
            for source in surface['sources']:
                b=city.B.unpack_from(original,h[8]+source[0]*16)
                if b[5]&1:total+=area(source_triangle(source))
            retained_area=sum(area(t['vertices']) for t in surface['retained'])
            self.assertAlmostEqual(total,retained_area+surface['covered_alpha_area']+
                                   surface['discarded_roundoff_area'],delta=total*1e-7)
            self.assertLess(surface['discarded_roundoff_area'],.25)
            for t in surface['retained']:
                src=source_triangle(t['source']);transform=np.vstack((src[:,6:9].T,np.ones(3)))
                for vertex in t['vertices']:
                    weights=np.linalg.lstsq(transform,[*vertex[6:9],1],rcond=None)[0]
                    self.assertGreaterEqual(weights.min(),-1e-7)
                    self.assertAlmostEqual(weights.sum(),1,places=7)
                    np.testing.assert_allclose(weights@src,vertex,atol=1e-6)
        if report['texture_budget']>=city.DEFAULT_TEXTURE_BUDGET:self.assertGreaterEqual(count,4)
        reference=os.environ.get('JGR_TEST_CITY_REFERENCE')
        if reference:
            prior=json.loads((Path(reference)/'report.json').read_text())
            by_sources={tuple(map(tuple,p['sources'])):p for p in report['surfaces']}
            for p in prior['surfaces']:
                q=by_sources[tuple(map(tuple,p['sources']))]
                for key in ('record','owner','vertices','world_extent','normal','image_size','page'):
                    self.assertEqual(p[key],q[key])

    @unittest.skipUnless(os.environ.get('JGR_TEST_FAR_PACKAGE'),'Prepared far package not configured')
    def test_original_near_sign_geometry_and_live_updates_preserved(self):
        work=Path(os.environ['JGR_TEST_FAR_PACKAGE']);assets=Path(os.environ['JGR_TEST_ASSETS'])
        a=(work.parent/'grind-three-20261115/grind_signs.gsp').read_bytes();b=(work/'grind_signs.gsp').read_bytes();ah=signs.H.unpack_from(a);bh=signs.H.unpack_from(b)
        for si in range(62):
            sa=signs.S.unpack_from(a,ah[12]+si*52);sb=signs.S.unpack_from(b,bh[12]+si*52)
            if sa[0]==0xffffffff or si&1:continue
            self.assertEqual(a[ah[14]+sa[4]*8:ah[14]+(sa[4]+sa[5])*8],b[bh[14]+sb[4]*8:bh[14]+(sb[4]+sb[5])*8])
            for da,db in zip(range(sa[1],sa[3]),range(sb[1],sb[3])):
                aa=signs.D.unpack_from(a,ah[13]+da*40);bb=signs.D.unpack_from(b,bh[13]+db*40)
                self.assertEqual(aa[4:],bb[4:]);self.assertEqual(aa[3],bb[3])
                for k in range(aa[3]):
                    ia=struct.unpack_from('<H',a,ah[16]+(aa[1]+k)*2)[0]+aa[0];ib=struct.unpack_from('<H',b,bh[16]+(bb[1]+k)*2)[0]+bb[0]
                    self.assertEqual(a[ah[15]+ia*24:ah[15]+(ia+1)*24],b[bh[15]+ib*24:bh[15]+(ib+1)*24])
        r=json.loads((work/'grind_signs.report.json').read_text());self.assertTrue(all(q['mean_error']==0 for q in r['atlases']))
        self.assertTrue(all(not q['resized'] for s in r['slots'] for q in s['regions']))
        self.assertTrue(all(s['draws_after']<=s['draws_before'] for s in r['slots']))

    @unittest.skipUnless(os.environ.get('JGR_TEST_FAR_PACKAGE'),'Prepared far package not configured')
    def test_city_cache_rejects_missing_mixed_and_corrupt_files(self):
        source=Path(os.environ['JGR_TEST_FAR_PACKAGE'])/'city'
        root=Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as temp:
            temp=Path(temp);cache=temp/'data/cache/grind_city';shutil.copytree(source,cache)
            harness=temp/'cache.c';harness.write_text('#include <stdio.h>\n#include "grind_city_cache.h"\nint main(void){return grind_city_cache_ready()?0:1;}\n')
            exe=temp/'cache';subprocess.run(['cc','-Wall','-Wextra','-Werror','-I'+str(root/'psp/src'),str(harness),'-o',str(exe)],check=True)
            def check(code):self.assertEqual(subprocess.run([str(exe)],cwd=temp).returncode,code)
            check(0)
            ready=cache/'ready.bin';seal=ready.read_bytes();ready.unlink();check(1);ready.write_bytes(seal)
            bad=bytearray(seal);bad[8]^=1;ready.write_bytes(bad);check(1);ready.write_bytes(seal)
            jrs=cache/'stage6.jrs';original=jrs.read_bytes();bad=bytearray(original);bad[28]^=1;jrs.write_bytes(bad);check(1);jrs.write_bytes(original)
            jrs.write_bytes(original[:-1]);check(1);jrs.write_bytes(original)
            # Desktop verification hashes on the computer, before publishing.
            manifest=b'synthetic manifest';bad=bytearray(seal);struct.pack_into('<I',bad,8,zlib.crc32(manifest));ready.write_bytes(bad)
            self.assertEqual(len(deploy.prepared_city_files(cache,manifest)),5)
            bad=bytearray(original);bad[-1]^=1;jrs.write_bytes(bad)
            with self.assertRaisesRegex(ValueError,'checksum'):deploy.prepared_city_files(cache,manifest)

if __name__=='__main__':unittest.main()
