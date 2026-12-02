"""Original parked Benz, patrol car and bus colliders and runtime registration/lifetime checks."""
import ctypes
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PoliceBenz(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='jgr-benz-')
        cls.work = Path(cls.temp.name)
        bridge = cls.work/'convert.c'
        bridge.write_text('''#include "portable_world_convert.h"
int convert(const char *gdi,const char *name,const char *out){JgrDisc*d=0;char e[256];if(jgr_disc_open(&d,gdi,e,sizeof e))return -1;FILE*f=fopen(out,"wb");int r=f?jgr_world_convert(d,name,f):-1;if(f)fclose(f);jgr_disc_close(d);return r;}
''')
        subprocess.run(['cc','-std=c11','-O2','-ffp-contract=off','-shared','-fPIC',
            '-Ipsp/src',str(bridge),'psp/src/portable_world_convert.c',
            'psp/src/portable_mission_convert.c','psp/src/portable_disc.c',
            '-lm','-o',str(cls.work/'convert.so')],cwd=ROOT,check=True)
        cls.lib = ctypes.CDLL(str(cls.work/'convert.so'))
        cls.lib.convert.argtypes = [ctypes.c_char_p,ctypes.c_char_p,ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    @unittest.skipUnless(os.environ.get('JGR_TEST_GDI'),'Original disc not supplied')
    def test_original_tree_and_runtime_contacts(self):
        from disc import Disc
        sys.path.insert(0,str(ROOT/'decompile/tools'))
        from ninjalib import placement_matrix,mscale,mmul,xform
        # (prepared file, ENEMY.AFS entry, pointer in the executable, node kinds,
        #  vertices, patches, triangles, {(surface, mask)}): the Benz of 0aed90,
        # then the formation patrol car and the bus of 0929bc.
        solids=(('policebenz.col',27,0x8c1b644c,[0,6],18,7,32,{(56,3)}),
                ('policecar.col',21,0x8c1b6258,[6],16,7,26,{(1,2),(16,1)}),
                ('policebus.col',21,0x8c1b6270,[6],8,3,10,{(1,2),(16,1)}))
        with Disc(Path(os.environ['JGR_TEST_GDI'])) as d:
            e=d.entry('1ST_READ.BIN');exe=d.extent(e.lba,e.size)
            e=d.entry('JETRADIO/ENEMY.AFS');table=d.extent(e.lba,2048);banks={}
            for index in {solid[1] for solid in solids}:
                off,size=struct.unpack_from('<II',table,8+index*8)
                skip=off%2048;banks[index]=d.extent(e.lba+off//2048,size+skip)[skip:]
        outputs=[]
        for name,index,pointer,kinds,vertices,patches,triangles,surfaces in solids:
            bank=banks[index]
            root=struct.unpack_from('<I',exe,pointer-0x8c010000)[0]
            rd=lambda fmt,a:struct.unpack_from(fmt,bank,a-0x8ca00000)
            records=[];nodes=[];patch_count=0;vertex_count=0
            def walk(a,parent):
                nonlocal patch_count,vertex_count
                while a:
                    kind,mask,mesh,_=rd('<HHII',a);nodes.append(kind)
                    pos=rd('<3f',a+12);rot=rd('<3i',a+24);scale=rd('<3f',a+36)
                    matrix=mmul(parent,mmul(placement_matrix(pos,rot),mscale(*scale)))
                    if kind==6:
                        vb,pb,nv,np=rd('<IIHH',mesh);patch_count+=np;vertex_count+=nv
                        for p in range(np):
                            idx,flags,mask,surf=rd('<IIHH',pb+p*36+24)
                            count=flags&65535;ids=rd('<'+'H'*(count+2),idx)
                            verts=[xform(matrix,rd('<3f',vb+i*12)) for i in ids]
                            for i in range(count):
                                wind=bool(flags&0x40000000)^(i&1)
                                tri=(verts[i],verts[i+1],verts[i+2]) if wind else (verts[i],verts[i+2],verts[i+1])
                                records.append(struct.pack('<9f4H',*(v for point in tri for v in point),surf,mask,
                                    bool(flags&0x80000000)|(0 if wind else 2),4))
                    else:self.assertEqual(kind,0)
                    child,sibling=rd('<II',a+60)
                    if child:walk(child,matrix)
                    a=sibling
            walk(root,[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1])
            self.assertEqual((nodes,vertex_count,patch_count,len(records)),(kinds,vertices,patches,triangles),name)
            self.assertEqual({struct.unpack_from('<HH',r,36) for r in records},surfaces,name)
            out=self.work/name
            self.assertEqual(self.lib.convert(os.fsencode(os.environ['JGR_TEST_GDI']),name.encode(),os.fsencode(out)),0,name)
            self.assertEqual(out.read_bytes(),struct.pack('<4sIII',b'COL1',triangles,0,0)+b''.join(records),name)
            outputs.append(out)
        if os.environ.get('JGR_BENZ_OUTPUT'):
            Path(os.environ['JGR_BENZ_OUTPUT']).write_bytes(outputs[0].read_bytes())
        fixture=self.work/'runtime'
        source=(ROOT/'psp/src/npc.c').read_text()
        def section(start,end):
            a=source.index(start);return source[a:source.index(end,a)]
        # Compile the source-table branch against the fixture disc's bound centre.
        generated=self.work/'generated/source_data'
        generated.mkdir(parents=True)
        sphere=struct.unpack_from('<4f',exe,0x8c1c9a98-0x8c010000)
        self.assertEqual(sphere[3],33.0)
        self.assertEqual(struct.unpack_from('<3f',exe,0x8c1c9b78-0x8c010000),(100,300,600))
        (generated/'npc_c__local_0.inc').write_text('const float local[3]={'+
            ','.join(x.hex()+'f' for x in sphere[:3])+'};\n')
        (self.work/'lifecycle.inc').write_text('void npcs_update_finish(void){}\nint chars_load(Chars *s,const char *path){(void)s;(void)path;return 0;}\n'+
            'int chars_load_sharing(Chars *s,const char *path,const Chars *owner,unsigned slot){assert(!owner && !slot);return chars_load(s,path);}\n'+
            section('static int parked_police(', 'static float ped_view_alpha')+
            section('static void parked_police_matrix(', 'static void npcs_vehicle_collision_sync(')+
            section('static void npcs_vehicle_collision_sync(', 'static float ground_y')+
            section('static float ground_y(', '/* Runtime model tables')+
            section('static int rival_has_anchor(', 'typedef struct { int attacks')+
            section('int npcs_load_groups(', 'int npcs_active(')+
            section('void npcs_set_list(', 'int npcs_group_spawn(')+
            section('int npcs_group_spawn(', 'void npcs_group_signal(')+
            section('void npcs_group_delete(', 'int npcs_group_active('))
        subprocess.run(['cc','-std=c11','-O1','-g','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-ffp-contract=off','-Ipsp/tests/stubs','-Ipsp/src',
            '-I'+str(self.work),'psp/tests/npc_vehicle_collision.c','-lm','-o',str(fixture)],cwd=ROOT,check=True)
        groups=[]
        if os.environ.get('JGR_TEST_ASSETS'):
            from audit_agent_cars import audit
            assets=Path(os.environ['JGR_TEST_ASSETS']).resolve()
            report=audit(os.environ['JGR_TEST_GDI'],assets)
            self.assertFalse(report['errors'])
            expected={'benz':{4:10,13:7,23:39,50:2,56:5},'car':{1:4,2:3,10:1,21:8},'bus':{1:4,2:2,20:1}}
            actual={'benz':{},'car':{},'bus':{}}
            for r in report['banks_with_parked_vehicles']:
                for c in r['cars']:
                    kind='benz' if c['type']==29 else 'car' if c['pose']==1 else 'bus'
                    actual[kind][r['bank']]=actual[kind].get(r['bank'],0)+1
            self.assertEqual(actual,expected)
            self.assertEqual((report['mission_records'],len(report['checked_banks']),report['mission_set_variants']),(159,47,62))
            groups=[str(assets/f'set{bank}_groups.bin') for bank in report['checked_banks']]
        subprocess.run([str(fixture),*map(str,outputs),*groups],cwd=self.work,check=True)


if __name__=='__main__':unittest.main()
