"""Build verified full 0x0 BINs; application updates are packaged separately. Pure filesystem work; no device/serial APIs."""
from pathlib import Path
import argparse,hashlib,json,re,shutil,struct,zipfile
from datetime import datetime, timezone, timedelta
from functools import reduce
from operator import xor

ROOT=Path(__file__).resolve().parents[1]
def sha(data):return hashlib.sha256(data).hexdigest()
def validate_image(data):
    if len(data)<24 or data[0]!=0xe9 or not 1<=data[1]<=16:raise ValueError('Invalid ESP image')
    if struct.unpack_from('<H',data,12)[0]!=9:raise ValueError('Expected ESP32-S3')
    if data[3]>>4!=3:raise ValueError('Expected an 8MB image header')
    cursor=24;checksum=0xef
    for _ in range(data[1]):
        if cursor+8>len(data):raise ValueError('Truncated segment header')
        _,size=struct.unpack_from('<II',data,cursor);cursor+=8
        if cursor+size>len(data):raise ValueError('Truncated segment')
        checksum=reduce(xor,data[cursor:cursor+size],checksum);cursor+=size
    checksum_at=((cursor+16)//16)*16-1
    if checksum_at>=len(data) or data[checksum_at]!=checksum:raise ValueError('ESP checksum mismatch')
    if data[23]!=1 or checksum_at+33>len(data):raise ValueError('Missing image digest')
    if hashlib.sha256(data[:checksum_at+1]).digest()!=data[checksum_at+1:checksum_at+33]:raise ValueError('ESP digest mismatch')

def partition_records(data):
    records=[];digest_checked=False
    for i in range(0,len(data)-31,32):
        magic,kind,subtype,offset,size,label,flags=struct.unpack_from('<HBBII16sI',data,i)
        if magic==0xebeb:
            if data[i:i+16]!=b'\xeb\xeb'+b'\xff'*14 or data[i+16:i+32]!=hashlib.md5(data[:i]).digest():raise ValueError('Partition MD5 mismatch')
            digest_checked=True;break
        if magic==0x50aa:
            records.append(dict(type=kind,subtype=subtype,offset=offset,size=size,name=label.split(b'\0')[0].decode()))
    if not records or not digest_checked:raise ValueError('Missing partition entries/digest')
    end=0x9000
    for record in sorted(records,key=lambda r:r['offset']):
        if record['offset']<end or not record['size'] or record['offset']+record['size']>0x800000:raise ValueError('Partition bounds/overlap')
        end=record['offset']+record['size']
    return records

def merge_parts(parts):
    ordered=sorted(parts,key=lambda p:p[0]);cursor=0;merged=bytearray()
    if [p[0] for p in ordered]!=[0,0x8000,0xe000,0x10000]:raise ValueError('Unexpected segment addresses')
    for offset,data in ordered:
        if not data or offset<cursor or offset+len(data)>0x800000:raise ValueError('Overlap/empty/oversize segment')
        merged.extend(b'\xff'*(offset-cursor));merged.extend(data);cursor=offset+len(data)
    if merged[0x9000:0xe000]!=b'\xff'*0x5000:raise ValueError('NVS is not erased in full image')
    return bytes(merged)

def verify_merge(data,parts):
    expected=merge_parts(parts)
    if data!=expected:raise ValueError('Merged image differs from its verified components')

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--notes-dir',default='docs/v1.4');args=parser.parse_args()
    version=re.search(r'kFirmwareVersion\s*=\s*"([^"]+)"',(ROOT/'src/firmware_info.h').read_text(encoding='utf-8')).group(1)
    if not re.fullmatch(r'[0-9]+\.[0-9]+(?:\.[0-9]+)?(?:-[A-Za-z0-9.-]+)?',version):raise ValueError('Unsafe version name')
    feeder_version=re.search(r'kFeederFirmwareVersion\s*=\s*"([^"]+)"',(ROOT/'feeder/src/firmware_info.h').read_text(encoding='utf-8')).group(1)
    if version!=feeder_version:raise ValueError('Firmware versions differ')
    from embed_web import generate
    if generate()!=(ROOT/'src/web_assets.h').read_text(encoding='utf-8'):raise ValueError('Stale embedded web')
    tag='v'+version
    notes=ROOT/args.notes_dir;release=ROOT/'releases'/('holofish-'+tag);out=release/'完整0x0固件'
    out.mkdir(parents=True,exist_ok=True)
    filenames={target:label+'_完整0x0_'+tag+'.bin' for target,label in [('aquarium','鱼缸_50mm'),('feeder','喂食器_StickS3')]}
    if any(p.name not in filenames.values() for p in out.iterdir()):raise ValueError('Unexpected files in full-BIN folder')
    result={'version':version,'protocol':2,'date':datetime.now(timezone(timedelta(hours=8))).date().isoformat(),'timezone':'Asia/Shanghai','flashOffset':'0x0','chip':'ESP32-S3','flashBytes':0x800000,
            'fullImagesOnly':True,'nvsWillBeCleared':True,'serialOpened':False,'deviceFlashed':False,'hardwareValidated':False,'files':{}}
    for target,build,framework,sources in [
        ('aquarium',ROOT/'.pio/build/esp32s3','framework-arduinoespressif32@3.20011.230801',[ROOT/'src',ROOT/'shared']),
        ('feeder',ROOT/'feeder/.pio/build/sticks3','framework-arduinoespressif32',[ROOT/'feeder/src',ROOT/'shared'])]:
        log=notes/('build-'+target+'.log')
        if not log.exists() or '[SUCCESS]' not in log.read_text(encoding='utf-8-sig'):raise ValueError('Build not successful: '+target)
        app=build/'firmware.bin';latest=max(p.stat().st_mtime for folder in sources for p in folder.rglob('*') if p.suffix in ('.cpp','.h'))
        if app.stat().st_mtime<latest:raise ValueError('Stale build: '+target)
        application=app.read_bytes()
        if version.encode() not in application:raise ValueError('Wrong application version')
        boot=(build/'bootloader.bin').read_bytes();table=(build/'partitions.bin').read_bytes()
        ota=(Path.home()/'.platformio/packages'/framework/'tools/partitions/boot_app0.bin').read_bytes()
        validate_image(boot);validate_image(application)
        records=partition_records(table)
        slots=[p for p in records if p['type']==0 and p['offset']==0x10000]
        if len(slots)!=1 or len(application)>slots[0]['size']:raise ValueError('Application does not fit')
        if not any(p['name']=='nvs' and p['offset']==0x9000 and p['size']==0x5000 for p in records):raise ValueError('Unexpected NVS layout')
        parts=[(0,boot),(0x8000,table),(0xe000,ota),(0x10000,application)]
        merged=merge_parts(parts);path=out/filenames[target];path.write_bytes(merged);verify_merge(path.read_bytes(),parts)
        elf=(build/'firmware.elf').read_bytes();elf_hash=sha(elf)
        if application[0xb0:0xd0].hex()!=elf_hash:raise ValueError('ELF does not match application')
        debug=release/'debug';debug.mkdir(exist_ok=True);shutil.copy2(build/'firmware.elf',debug/(target+'.elf'))
        result['files'][filenames[target]]=dict(target=target,bytes=len(merged),sha256=sha(merged),elfSha256=elf_hash,partitions=records,
            components=[dict(offset=offset,bytes=len(data),sha256=sha(data)) for offset,data in parts])
    archive=release/('完整0x0固件_'+tag+'.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name in filenames.values():z.write(out/name,'完整0x0固件/'+name)
    with zipfile.ZipFile(archive) as z:
        if z.testzip() or len(z.namelist())!=2:raise ValueError('ZIP verification failed')
        for name in filenames.values():
            if z.read('完整0x0固件/'+name)!=(out/name).read_bytes():raise ValueError('ZIP content mismatch')
    result['archive']=dict(file=archive.name,bytes=archive.stat().st_size,sha256=sha(archive.read_bytes()))
    (release/'完整0x0固件-SHA256.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    for source,dest in [('发布说明.md','README-发布说明.md'),('完整固件烧录说明.md','完整0x0固件-说明.md')]:
        shutil.copy2(notes/source,release/dest)
    source_hashes={}
    for folder in ['src','feeder/src','shared','web','tools','tests']:
        for p in sorted((ROOT/folder).rglob('*')):
            if p.is_file() and p.suffix in ('.h','.cpp','.js','.cjs','.css','.html','.py','.inc'):
                source_hashes[p.relative_to(ROOT).as_posix()]=sha(p.read_bytes())
    (release/'source-hashes.json').write_text(json.dumps(source_hashes,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'release':str(release),'files':{n:{k:v[k] for k in ['bytes','sha256']} for n,v in result['files'].items()},'archive':result['archive'],'serialOpened':False},ensure_ascii=False,indent=2))
    return release
if __name__=='__main__':main()
