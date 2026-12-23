"""Run with python -B installer/test_chd.py path/to/extracted/setup. No game files needed."""
from pathlib import Path
import hashlib, struct, subprocess, sys, tempfile
import prepare as p

def reject(action, expected):
    try:
        action()
    except ValueError as exc:
        assert expected in str(exc), exc
    else:
        raise AssertionError('Expected rejection: '+expected)
    print('PASS reject',expected)

def test(root, tmp):
    tool=root/'tools/chdman.exe'
    decoder=root/'app/chdr.dll'
    fake=tmp/'invalid.chd'
    for size,sector,reason in [(p.LARGE_SIZE+512,512,'512-byte sectors'),(p.DISK_SIZE,2048,'512-byte sectors'),
                               (p.DISK_SIZE,512,'Wrong disk contents')]:
        h=bytearray(124)
        struct.pack_into('>8sII',h,0,b'MComprHD',124,5)
        struct.pack_into('>Q',h,32,size)
        struct.pack_into('>II',h,56,4096,sector)
        fake.write_bytes(h)
        reject(lambda:p.header(fake),reason)
    h[104]=1
    fake.write_bytes(h)
    reject(lambda:p.header(fake),'parent disk')
    fake.write_bytes(h[:93])
    reject(lambda:p.header(fake),'CHD v5')
    # Tiny fixtures exercise the real converter and game decoder, including partial last blocks.
    ref=bytes(range(256))*2*16*63
    p.DISK_SIZE=len(ref)
    p.LARGE_SIZE=2*len(ref)
    p.DISK_SHA256=hashlib.sha256(ref).hexdigest()
    p.RAW_SHA1=hashlib.sha1(ref).hexdigest()
    def create(name,data):
        disk=tmp/(name+'.chd')
        raw=tmp/(name+'.raw')
        raw.write_bytes(data)
        subprocess.run([tool,'createhd','-i',raw,'-o',disk,'-chs',str(len(data)//len(ref))+',16,63',
                        '-hs','4096','-c','zlib','-np','2'],creationflags=subprocess.CREATE_NO_WINDOW,
                       check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        return disk
    def check(disk,tag):
        stage=tmp/tag
        stage.mkdir()
        target=stage/'disk.chd'
        original=disk.read_bytes()
        source,verified=p.import_chd(disk,tool,stage,target)
        p.disk_digest(target,decoder,source,verified)
        assert original==disk.read_bytes()
        print('PASS',tag)
    check(create('small',ref),'reference')
    check(create('extended',ref+bytes(len(ref))),'zero-extension')
    other=create('other',ref+ref)
    reject(lambda:check(other,'bad-tail'),'Unrecognized extended')
    changed=create('changed',bytes([1])+ref[1:]+bytes(len(ref)))
    reject(lambda:check(changed,'bad-prefix'),'Unrecognized extended')
    # Use a known tiny CHD as a stand-in for the MAME identity, never alter production constants.
    p.MAME_SHA1=p.identity(other)[3]
    check(other,'registered-fixture')
    header=bytearray(changed.read_bytes())
    header[84:104]=bytes.fromhex(p.MAME_SHA1)
    changed.write_bytes(header)
    reject(lambda:check(changed,'spoofed'),'verification failed')

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as d:
        test(Path(sys.argv[1]).resolve(),Path(d))

