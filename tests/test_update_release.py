from pathlib import Path
import copy, hashlib, json, struct, sys, tempfile, unittest, zipfile
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
import package_update_release as update
from package_full_release import merge_parts, sha, partition_records

def fixture():
    # Test image has a real ESP checksum/digest and an app descriptor ELF hash.
    app=bytearray(24);app[0]=0xe9;app[1]=1;app[3]=0x30;app[12]=9;app[23]=1
    payload=bytearray(256);payload[144:176]=bytes(range(32))
    app.extend(struct.pack('<II',0x42000020,len(payload)));app.extend(payload)
    checksum=0xef
    for v in payload:checksum^=v
    app.extend(bytes(((len(app)+16)//16)*16-1-len(app)));app.append(checksum)
    app.extend(hashlib.sha256(app).digest());app=bytes(app)
    entries=struct.pack('<HBBII16sI',0x50aa,1,2,0x9000,0x5000,b'nvs',0)
    entries+=struct.pack('<HBBII16sI',0x50aa,0,16,0x10000,0x20000,b'app0',0)
    table=entries+b'\xeb\xeb'+b'\xff'*14+hashlib.md5(entries).digest()
    parts=[(0,b'boot'),(0x8000,table),(0xe000,b'ota'),(0x10000,app)]
    image=merge_parts(parts)
    info=dict(target='aquarium',bytes=len(image),sha256=sha(image),elfSha256=app[0xb0:0xd0].hex(),
        partitions=partition_records(table),components=[dict(offset=o,bytes=len(b),sha256=sha(b)) for o,b in parts])
    return app,image,info

class UpdateReleaseTests(unittest.TestCase):
    def test_valid_app_is_exact_full_image_tail(self):
        app,image,info=fixture();h,p=update.validate_update(app,image,info)
        self.assertEqual(h,info['components'][1]['sha256']);self.assertEqual(p['offset'],0x10000)
        self.assertEqual(image[0x9000:0xe000],b'\xff'*0x5000)
    def test_reject_bootloader_address(self):
        app,image,info=fixture()
        for offset in [0,0x1000,0x8000,0x9000,0xe000,0x11000]:
            with self.subTest(offset=offset), self.assertRaisesRegex(ValueError,'address'):
                update.validate_update(app,image,info,offset)
    def test_reject_app_corruption_or_full_package_as_update(self):
        app,image,info=fixture()
        for bad in [app[:-1], bytes([0])+app[1:], image]:
            with self.assertRaises(ValueError):update.validate_update(bad,image,info)
    def test_reject_full_image_corruption(self):
        app,image,info=fixture();bad=bytearray(image);bad[0x9000]=0
        with self.assertRaisesRegex(ValueError,'Full image'):update.validate_update(app,bad,info)
    def test_reject_elf_mismatch(self):
        app,image,info=fixture();info['elfSha256']='00'*32
        with self.assertRaisesRegex(ValueError,'ELF'):update.validate_update(app,image,info)
    def test_reject_partition_manifest_mismatch(self):
        app,image,info=fixture();info['partitions'][1]['offset']=0x1000
        with self.assertRaisesRegex(ValueError,'Partition records'):update.validate_update(app,image,info)
    def test_reject_wrong_partition_hash(self):
        app,image,info=fixture();info['components'][1]['sha256']='00'*32
        with self.assertRaisesRegex(ValueError,'Partition component'):update.validate_update(app,image,info)
    def test_reject_missing_application_component(self):
        app,image,info=fixture();info['components'].pop()
        with self.assertRaises(ValueError):update.validate_update(app,image,info)
    def test_two_bin_zip_and_manifest_and_safety_contract(self):
        app,image,info=fixture()
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder);release=root/'releases/holofish-v1.0';full=release/'完整0x0固件';full.mkdir(parents=True)
            files={}
            for target,label in [('aquarium','鱼缸_50mm'),('feeder','喂食器_StickS3')]:
                name=label+'_完整0x0_v1.0.bin';record=copy.deepcopy(info);record['target']=target;files[name]=record;(full/name).write_bytes(image)
            manifest=dict(version='1.0',protocol=2,date='2026-12-07',timezone='Asia/Shanghai',flashOffset='0x0',chip='ESP32-S3',flashBytes=0x800000,files=files)
            (release/'完整0x0固件-SHA256.json').write_text(json.dumps(manifest),encoding='utf-8')
            with patch.object(update,'ROOT',root):result=update.generate(release)
            self.assertEqual(len(list((release/'应用更新0x10000固件').iterdir())),2)
            self.assertTrue(result['requiresSamePartitionTable'] and result['requiresActiveApp0'])
            self.assertFalse(result['eraseAllAllowed'] or result['containsNvs'] or result['serialOpened'])
            for name,record in result['files'].items():
                self.assertEqual((release/'应用更新0x10000固件'/name).read_bytes(),app)
                self.assertEqual(record['flashOffset'],'0x10000')
            with zipfile.ZipFile(release/result['archive']['file']) as z:
                self.assertEqual(len(z.namelist()),2);self.assertIsNone(z.testzip())
                for name in z.namelist():self.assertEqual(z.read(name),app)
    def test_update_module_never_accesses_device(self):
        source=(ROOT/'tools/package_update_release.py').read_text(encoding='utf-8')
        for text in ['import serial','import subprocess','write_flash','--port']:
            self.assertNotIn(text,source)
    def test_device_versions_stay_synchronized(self):
        import re
        a=re.search(r'kFirmwareVersion\s*=\s*"([^" ]+)"',(ROOT/'src/firmware_info.h').read_text()).group(1)
        b=re.search(r'kFeederFirmwareVersion\s*=\s*"([^" ]+)"',(ROOT/'feeder/src/firmware_info.h').read_text()).group(1)
        self.assertEqual(a,b)
if __name__=='__main__':unittest.main()
