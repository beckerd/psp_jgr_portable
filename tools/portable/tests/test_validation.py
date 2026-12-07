import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from semantic import cans_digest
from observations import validate
from package import MANIFEST_NAME, LAYOUT_VERSION, asset_location, asset_manifest
from setup_assets import check_output, publish, publish_device_pack


def cans(keys):
    return b'CAN3'+struct.pack('<II',len(keys),2)+b''.join(struct.pack('<III4f',subset,0,key,1.,2.,3.,4.) for subset,key in keys)


class ValidationTests(unittest.TestCase):
    def test_full_pack_requires_matching_seal_manifest_and_every_asset(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp).resolve()
            game=root/'game'
            data=game/'data/assets'
            name='model.bin'
            content=b'fixture'
            row=dict(path=name,bytes=len(content),sha256=hashlib.sha256(content).hexdigest(),crc32=zlib.crc32(content))
            asset=data/asset_location(name)
            asset.parent.mkdir(parents=True)
            asset.write_bytes(content)
            manifest=asset_manifest([row])
            (data/MANIFEST_NAME).write_bytes(manifest)
            seal=game/'data/cache/assets.checked'
            seal.parent.mkdir()
            receipt=f'JGR_CHECKED 1\n{zlib.crc32(manifest):08x} {LAYOUT_VERSION} 1 00000000\n'.encode()
            out=root/'published'
            for value in (None,receipt[:-2],receipt.replace(b'JGR_CHECKED 1',b'JGR_CHECKED 9')):
                if value is not None:
                    seal.write_bytes(value)
                with self.subTest(receipt=value), self.assertRaisesRegex(ValueError,'receipt or manifest'):
                    publish_device_pack(game,out,[row],manifest,{})
                self.assertFalse(out.exists())
            seal.write_bytes(receipt)
            (data/MANIFEST_NAME).write_bytes(manifest+b'extra')
            with self.assertRaisesRegex(ValueError,'receipt or manifest'):
                publish_device_pack(game,out,[row],manifest,{})
            (data/MANIFEST_NAME).write_bytes(manifest)
            asset.unlink()
            with self.assertRaisesRegex(ValueError,'inventory'):
                publish_device_pack(game,out,[row],manifest,{})
            asset.write_bytes(b'corrupt')
            with self.assertRaisesRegex(ValueError,'Copied asset verification'):
                publish_device_pack(game,out,[row],manifest,{})
            self.assertFalse(out.exists())
            self.assertFalse((root/'published.partial').exists())
            asset.write_bytes(content)
            publish_device_pack(game,out,[row],manifest,{'fingerprint':'test'})
            self.assertEqual((out/name).read_bytes(),content)
            self.assertEqual((out/MANIFEST_NAME).read_bytes(),manifest)
            self.assertEqual(json.loads((out/'catalog.json').read_bytes())['files'][0]['crc32'],f'{row["crc32"]:08x}')

    def test_existing_partial_output_is_preserved(self):
        with tempfile.TemporaryDirectory() as tmp:
            partial=Path(tmp)/'pack.partial'
            partial.mkdir()
            marker=partial/'owned'
            marker.write_text('existing')
            with self.assertRaisesRegex(ValueError,'concurrent publication'):
                check_output(Path(tmp)/'pack')
            self.assertEqual(marker.read_text(),'existing')

    def test_identity_renaming_preserves_aliases_and_namespaces(self):
        self.assertEqual(cans_digest(cans([(0,10),(0,10),(1,10),(1,20),(0,0)])),
                         cans_digest(cans([(0,99),(0,99),(1,7),(1,99),(0,0)])))
        self.assertNotEqual(cans_digest(cans([(0,10),(0,10)])),cans_digest(cans([(0,10),(0,20)])))
        self.assertNotEqual(cans_digest(cans([(0,0)])),cans_digest(cans([(0,10)])))
        a=bytearray(cans([(0,10)]));struct.pack_into('<f',a,24,5.)
        self.assertNotEqual(cans_digest(a),cans_digest(cans([(0,10)])))

    def test_capture_receipt_rejects_wrong_disc_and_private_state(self):
        with tempfile.TemporaryDirectory() as tmp:
            path=Path(tmp);fp={'fingerprint':'test'}
            receipt=dict(schema=1,disc=fp,fresh_boot=True,private_states_used=False,capture_complete=True,
                         exit_code=0,emulator_sha256='0'*64,kind='title')
            for name in ('title_actor_camera.bin','title.csv'):(path/name).write_bytes(b'fixture')
            (path/'capture.json').write_text(json.dumps(receipt))
            self.assertEqual(validate(path,fp)[0],'title')
            with self.assertRaises(ValueError):validate(path,{'fingerprint':'other'})
            for field,value in [('private_states_used',True),('capture_complete',False),('fresh_boot',False)]:
                bad=dict(receipt);bad[field]=value;(path/'capture.json').write_text(json.dumps(bad))
                with self.subTest(field=field),self.assertRaises(ValueError):validate(path,fp)

    def test_atomic_publish_verifies_bytes_and_preserves_existing_destination(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);src=root/'source';src.mkdir();(src/'asset').write_bytes(b'fixture')
            row=dict(path='asset',bytes=7,sha256=hashlib.sha256(b'fixture').hexdigest(),crc32=f'{zlib.crc32(b"fixture"):08x}')
            bad=dict(row);bad['sha256']='0'*64
            with self.assertRaises(ValueError):publish(src,root/'bad',[bad],{})
            self.assertFalse((root/'bad').exists());self.assertFalse((root/'bad.partial').exists())
            publish(src,root/'pack',[row],{})
            self.assertEqual((root/'pack/asset').read_bytes(),b'fixture')
            self.assertTrue(json.loads((root/'pack/catalog.json').read_text())['complete'])
            with self.assertRaises(ValueError):publish(src,root/'pack',[row],{})
            self.assertEqual((root/'pack/asset').read_bytes(),b'fixture')

if __name__=='__main__':unittest.main()
