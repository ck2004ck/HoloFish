from pathlib import Path
import sys,unittest,hashlib,struct
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from package_full_release import validate_image,merge_parts,verify_merge,partition_records

def image():
    data=bytearray(24);data[0]=0xe9;data[1]=1;data[3]=0x30;data[12]=9;data[23]=1
    payload=b'firmware';data.extend(struct.pack('<II',0x42000020,len(payload)));data.extend(payload)
    crc=0xef
    for b in payload:crc^=b
    data.extend(bytes(((len(data)+16)//16)*16-1-len(data)));data.append(crc)
    data.extend(hashlib.sha256(data).digest());return bytes(data)
class FullReleaseTests(unittest.TestCase):
    def test_valid_local_image(self):validate_image(image())
    def test_reject_modified_image(self):
        data=bytearray(image());data[33]^=1
        with self.assertRaisesRegex(ValueError,'checksum'):validate_image(data)
    def test_reject_hash_damage(self):
        data=bytearray(image());data[-1]^=1
        with self.assertRaisesRegex(ValueError,'digest'):validate_image(data)
    def test_reject_wrong_chip(self):
        data=bytearray(image());data[12]=0
        with self.assertRaisesRegex(ValueError,'ESP32-S3'):validate_image(data)
    def test_reject_wrong_flash_size(self):
        data=bytearray(image());data[3]=0x20
        with self.assertRaisesRegex(ValueError,'8MB'):validate_image(data)
    def test_full_image_retains_segments_and_erases_nvs_gaps(self):
        parts=[(0,image()),(0x8000,b'part'),(0xe000,b'ota'),(0x10000,image())]
        data=merge_parts(parts);verify_merge(data,parts)
        self.assertEqual(data[0x9000:0xe000],b'\xff'*0x5000)
        for offset,part in parts:self.assertEqual(data[offset:offset+len(part)],part)
    def test_modified_merge_is_rejected(self):
        parts=[(0,image()),(0x8000,b'part'),(0xe000,b'ota'),(0x10000,image())]
        data=bytearray(merge_parts(parts));data[0x9000]=0
        with self.assertRaises(ValueError):verify_merge(data,parts)
    def test_overlap_and_wrong_offsets_rejected(self):
        with self.assertRaises(ValueError):merge_parts([(0,b'x'*0x8001),(0x8000,b'p'),(0xe000,b'o'),(0x10000,b'a')])
        with self.assertRaises(ValueError):merge_parts([(0,b'x'),(0x9000,b'p'),(0xe000,b'o'),(0x10000,b'a')])
    def test_partition_digest_and_bounds(self):
        entry=struct.pack('<HBBII16sI',0x50aa,1,2,0x9000,0x5000,b'nvs',0)
        data=entry+b'\xeb\xeb'+b'\xff'*14+hashlib.md5(entry).digest()
        self.assertEqual(partition_records(data)[0]['name'],'nvs')
    def test_partition_corruption_is_rejected(self):
        entry=struct.pack('<HBBII16sI',0x50aa,1,2,0x9000,0x5000,b'nvs',0)
        data=bytearray(entry+b'\xeb\xeb'+b'\xff'*14+hashlib.md5(entry).digest());data[5]^=1
        with self.assertRaisesRegex(ValueError,'MD5'):partition_records(data)
    def test_current_entrypoint_packages_full_and_app_separately(self):
        source=(ROOT/'tools/package_release.py').read_text()
        self.assertIn('from package_full_release import main',source)
        self.assertIn('from package_update_release import generate',source)
        source=(ROOT/'tools/package_full_release.py').read_text(encoding='utf-8')
        for forbidden in ['import serial','import subprocess','flash.py','--port','write_flash']:
            self.assertNotIn(forbidden,source)
if __name__=='__main__':unittest.main()
