"""Application-only release packaging. Filesystem only; no flashing or device access."""
from pathlib import Path
import json, zipfile
from package_full_release import ROOT, sha, validate_image, partition_records

APP_OFFSET = 0x10000

def validate_update(application, full_image, info, offset=APP_OFFSET):
    # Never produce a misleading 0x1000 file: that address lies in the bootloader.
    if offset != APP_OFFSET:
        raise ValueError('Application update address must be 0x10000, not 0x1000')
    if len(full_image) != info['bytes'] or sha(full_image) != info['sha256']:
        raise ValueError('Full image hash/size mismatch')
    component = next((c for c in info['components'] if c['offset'] == APP_OFFSET), None)
    if not component or len(application) != component['bytes'] or sha(application) != component['sha256']:
        raise ValueError('Application component hash/size mismatch')
    if full_image[APP_OFFSET:] != application:
        raise ValueError('Update is not the full image application')
    validate_image(application)
    if application[0xb0:0xd0].hex() != info['elfSha256']:
        raise ValueError('Update ELF binding mismatch')
    table_component = next(c for c in info['components'] if c['offset'] == 0x8000)
    table = full_image[0x8000:0x8000+table_component['bytes']]
    if sha(table) != table_component['sha256']:
        raise ValueError('Partition component hash mismatch')
    partitions = partition_records(table)
    if partitions != info['partitions']:
        raise ValueError('Partition records mismatch')
    slots = [p for p in partitions if p['type'] == 0 and p['offset'] == offset]
    if len(slots) != 1 or len(application) > slots[0]['size']:
        raise ValueError('Update exceeds app0 partition')
    return table_component['sha256'], slots[0]

def generate(release):
    release = Path(release).resolve()
    if release.parent != (ROOT/'releases').resolve():
        raise ValueError('Release must be a direct child of workspace releases')
    full = json.loads((release/'完整0x0固件-SHA256.json').read_text(encoding='utf-8'))
    if full['flashOffset'] != '0x0' or full['chip'] != 'ESP32-S3' or full['flashBytes'] != 0x800000:
        raise ValueError('Unexpected full release target')
    tag = 'v'+full['version']
    out = release/'应用更新0x10000固件'
    names = {info['target']: name.replace('_完整0x0_', '_应用更新0x10000_') for name, info in full['files'].items()}
    if set(names) != {'aquarium','feeder'}:
        raise ValueError('Need exactly aquarium and feeder')
    out.mkdir(exist_ok=True)
    if any(p.name not in names.values() for p in out.iterdir()):
        raise ValueError('Unexpected file in application update folder')
    result = dict(version=full['version'], date=full['date'], timezone=full['timezone'], protocol=full['protocol'],
                  chip='ESP32-S3', flashBytes=0x800000, flashOffset='0x10000', applicationOnly=True,
                  containsBootloader=False, containsPartitionTable=False, containsOtaSelection=False, containsNvs=False,
                  requiresSamePartitionTable=True, requiresActiveApp0=True, eraseAllAllowed=False,
                  serialOpened=False, deviceFlashed=False, hardwareValidated=False, files={})
    for name, info in full['files'].items():
        image = (release/'完整0x0固件'/name).read_bytes()
        application = image[APP_OFFSET:]
        table_hash, slot = validate_update(application, image, info)
        target = info['target']; filename = names[target]
        (out/filename).write_bytes(application)
        if (out/filename).read_bytes() != application:
            raise ValueError('Written update differs')
        result['files'][filename] = dict(target=target, bytes=len(application), sha256=sha(application),
            flashOffset='0x10000', fullImage=name, elfSha256=info['elfSha256'],
            requiredPartitionTableSha256=table_hash, partition=slot)
    archive = release/('应用更新0x10000固件_'+tag+'.zip')
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for filename in names.values(): z.write(out/filename, '应用更新0x10000固件/'+filename)
    with zipfile.ZipFile(archive) as z:
        if len(z.namelist()) != 2 or z.testzip(): raise ValueError('Update ZIP verification failed')
        for filename in names.values():
            if z.read('应用更新0x10000固件/'+filename) != (out/filename).read_bytes():
                raise ValueError('Update ZIP content mismatch')
    result['archive'] = dict(file=archive.name, bytes=archive.stat().st_size, sha256=sha(archive.read_bytes()))
    (release/'应用更新0x10000固件-SHA256.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(dict(updateRelease=str(out),flashOffset='0x10000',files=result['files'],serialOpened=False),ensure_ascii=False,indent=2))
    return result
