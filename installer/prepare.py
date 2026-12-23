"""Bygg en ny privat datamapp från eget CBR2 Ver. B-kort, BIOS och hårddisk."""
from pathlib import Path
import argparse, gzip, hashlib, json, os, re, shutil, struct, subprocess, sys, tempfile

CARD_SIZE = 8_650_752
DISK_SIZE = 40_060_403_712
LARGE_SIZE = 41_110_142_976
# mamedev/mame, src/mame/namco/namcops2.cpp, DISK_IMAGE_READONLY("cbr1-ha").
# This is the combined CHD identity, NOT the raw Data SHA1.
MAME_SHA1 = 'aaaa389c6c0779c2177d2742b00f24ebe7039937'
SIDECAR_SHA256 = 'd9e6bcdf1769565ffdc98f17a5f7271a645e2f6d18c4778637718957e527fad7'
RAW_SHA1 = '4ed11baaef9ea51afba72390e363c19df21984d6'
CHD_BYTES = 2_093_274_714
CHD_SHA = '4adb9af30fb9b39cb94c9784f1f01285fc93dcd51f37996e1494ea9b0dcd4a55'
MODULES = {
    'vpn3-guest.dll': (53_839_872,'84a874dbf8f0a66e7861983fe455c7805fb0b4116834afcf5317f54497b469d3'),
    'cbrpair.dll': (54_302_208,'ea55b8a5f47ba3a519bbffd43ad53cf46a0ca14142b659d8bdfec3e70a30bbe9'),
}
# Hash of the complete, sorted path -> [size, SHA-256] map. This binds every
# sidecar, both guest modules, CHD, ROM modules and ELF to this World B revision.
EXPECTED = '0951a122a6182dc05f5eece43f075bab9ce904cc4e8baafa7f2843f9d5937cf6'

def require(ok, message):
    if not ok: raise ValueError(message)

def sha(data):
    return hashlib.sha256(data).hexdigest()

def program_card(source):
    def supported(p):
        return p.is_file() and p.name.lower().endswith(('.ps2','.bin','.ps2.gz','.bin.gz'))
    if source.is_dir():
        matches=[p for p in source.iterdir() if supported(p) and 'cbr1' not in p.name.lower()
                 and (p.suffix.lower()!='.bin' or p.stat().st_size==CARD_SIZE)]
        require(len(matches)==1,'Select one World Ver. B program card using File.')
        source=matches[0]
    require(supported(source),'Choose a program card (.ps2, .bin, .ps2.gz or .bin.gz).')
    return source

def read_card(source):
    path=program_card(source)
    with path.open('rb') as raw:
        compressed=raw.read(2)==bytes((0x1f,0x8b))
        raw.seek(0)
        if compressed:
            with gzip.GzipFile(fileobj=raw) as stream:
                return stream.read(CARD_SIZE+1)
        return raw.read(CARD_SIZE+1)

def from_card(card):
    require(len(card)==CARD_SIZE and sha(card)=='aaaca41a454d0c4bab862c57feae19e41bb72db5df8ec02554ddfc24a3f5fd8f',
            'Fel programkort. Välj NM00021 CBR2 Ver. B World med ECC.')
    def u32(data,start):
        return struct.unpack_from('<I',data,start)[0]
    require(card.startswith(b'Sony PS2 Memory Card Format ') and
            struct.unpack_from('<HH',card,0x28)==(512,2) and u32(card,0x30)==8192,'Ogiltig kortgeometri.')
    start,bound,root=struct.unpack_from('<III',card,0x34)
    require(start+bound<=8192 and root<bound,'Felaktig rotkatalog.')
    def block(number):
        require(0<=number<8192,'Felaktigt kortblock.')
        base=number*1056
        return card[base:base+512]+card[base+528:base+1040]
    def chain(head,length):
        require(0<=length<=bound*1024,'Ogiltig fillängd på kortet.')
        out=bytearray()
        visited=set()
        current=head
        while len(out)<length:
            require(0<=current<bound and current not in visited,'Skadad kortkedja.')
            visited.add(current)
            out.extend(block(start+current))
            if len(out)>=length: break
            page,index=divmod(current,256)
            table=u32(block(u32(card,0x50)),4*page)
            entry=u32(block(table),4*index)
            require(entry>=0x80000000 and entry!=0xffffffff,'Ofullständig kortkedja.')
            current=entry&0x7fffffff
        return bytes(out[:length])
    entries=chain(root,u32(block(start+root),4)*512)
    files={}
    for pos in range(0,len(entries),512):
        if struct.unpack_from('<H',entries,pos)[0]&0x8010!=0x8010:continue
        name=entries[pos+64:pos+96].split(b'\0',1)[0].decode('ascii')
        if name in ('.','..'):continue
        require(re.fullmatch(r'[A-Za-z0-9_][A-Za-z0-9._-]*',name) and name not in files,
                'Ogiltigt eller dubbelt filnamn på kortet.')
        files[name]=chain(u32(entries,pos+16),u32(entries,pos+4))
    require(len(files)==54 and 'CBRLOAD' in files and 'IOPRP' in files,'Ofullständigt programkort.')
    return files

def iop_modules(iop):
    # ROMDIR lists module sizes. Each data region starts on a 16-byte boundary.
    require(iop.startswith(b'RESET\0') and iop[16:23]==b'ROMDIR\0','IOPRP saknar ROMDIR.')
    size=struct.unpack_from('<I',iop,28)[0]
    require(32<=size<=len(iop) and size%16==0,'Felaktig ROMDIR-storlek.')
    offset=0
    selected={}
    for pos in range(0,size,16):
        raw,_,length=struct.unpack_from('<10sHI',iop,pos)
        name=raw.split(b'\0',1)[0]
        if not name:break
        require(offset+length<=len(iop),'Ofullständigt IOPRP-block.')
        if name in (b'IOMAN',b'FILEIO'):
            selected['rom0/'+name.decode('ascii')]=iop[offset:offset+length]
        offset+=(length+15)&~15
    require(len(selected)==2,'IOMAN eller FILEIO saknas i IOPRP.')
    return selected

def initial_data(source,bios):
    card=read_card(source)
    files=from_card(card)
    elf=files.pop('CBRLOAD')
    require(sha(elf)=='61876aaebfd02ad8793ac9b887ee01432d91e8f47c896d5e50e8678fa8f34e89','Fel version av CBRLOAD.')
    require(bios.is_file() and bios.stat().st_size==2097152,'Välj den egna filen r27v1602f.8g.')
    raw=bios.read_bytes()
    require(sha(raw)=='5ec8cacdc07583691e12d8260be8359c43980429edd455878508faa5d0644ed0','Fel BIOS-version.')
    tail=raw[611248:611248+89528]
    boot=bytearray(elf+tail)
    struct.pack_into('<H',boot,44,5)
    struct.pack_into('<8I',boot,180,1,len(elf),0,0,len(tail),len(tail),4,16)
    return {'mc0.ps2':card,'CBR2.elf':boot,**{'mc0/'+k:v for k,v in files.items()},
            **iop_modules(files['IOPRP']),'rom0/DAEMON':raw[1466800:1466800+9952],
            'rom0/MCMANO':raw[923776:923776+81733]}

def reserve(path,minimum):
    require(shutil.disk_usage(path).free>=minimum,'För lite ledigt utrymme. Importen avbryts.')

# Same 62-file map as EXPECTED, using logical bytes and SHA-256 for disk.chd.
LOGICAL_EXPECTED = 'fd305a05da8712e13694f2cfc1503c2f52ab4b36e53c8d0a9748a1098989bafd'
DISK_SHA256 = '6677ee680340fb628b75e41e05474715bc236dcca33010d8bf522371ad01879a'

def identity(chd):
    require(chd.is_file(),'The selected CHD file is missing.')
    with chd.open('rb') as f:
        data=f.read(124)
    require(len(data)==124 and struct.unpack_from('>8sII',data)==(b'MComprHD',124,5),
            'Expected a CHD v5 disk. Check the version and whether the file is complete.')
    require(not any(data[104:124]),'Select a standalone CHD. This file needs a parent disk.')
    logical=struct.unpack_from('>Q',data,32)[0]
    hunk,unit=struct.unpack_from('>II',data,56)
    require(logical in (DISK_SIZE,LARGE_SIZE) and unit==512,
            f'CBR1-HA requires {DISK_SIZE:,} or {LARGE_SIZE:,} bytes and 512-byte sectors. Found {logical:,} bytes and {unit}-byte sectors.')
    require(hunk and hunk%512==0 and (65536%hunk==0 or hunk%65536==0),
            f'Unsupported CHD block size ({hunk} bytes). Select a compatible CHD or the original .img.gz.')
    require(logical==LARGE_SIZE or data[64:84].hex()==RAW_SHA1,
            f'Wrong disk contents. Expected CBR1-HA Data SHA1 {RAW_SHA1}, found {data[64:84].hex()}. Recompression cannot change disk contents.')
    return logical,hunk,data[64:84].hex(),data[84:104].hex(),data[16:32]

def header(chd):
    return identity(chd)[1]

def padded_reference(digest, logical, tail_empty):
    return logical==LARGE_SIZE and digest==DISK_SHA256 and tail_empty

def disk_digest(path, library, source_id, verified_mame):
    logical,hunk,data_sha1,_,_=identity(path)
    require(hunk==65536 and logical==source_id[0] and data_sha1==source_id[2],
            'Converted CHD size or Data SHA1 does not match the selected image.')
    # Read the converted file through the same CHD decoder used by the game.
    import ctypes as c
    lib=c.CDLL(str(library.resolve(strict=True)))
    lib.chd_open.argtypes=(c.c_char_p,c.c_int,c.c_void_p,c.POINTER(c.c_void_p))
    lib.chd_read.argtypes=(c.c_void_p,c.c_uint32,c.c_void_p)
    lib.chd_close.argtypes=(c.c_void_p,)
    lib.chd_close.restype=None
    handle=c.c_void_p()
    buf=c.create_string_buffer(65536)
    digest=hashlib.sha256()
    raw=hashlib.sha1()
    tail_empty=True
    # Use a relative filename for chdr.dll even for Unicode setup paths.
    previous=Path.cwd()
    try:
        os.chdir(path.parent)
        require(lib.chd_open(path.name.encode('ascii'),1,None,c.byref(handle))==0,
                'Cannot open the converted CHD with the game decoder.')
        try:
            for i in range((logical+65535)//65536):
                require(lib.chd_read(handle,i,buf)==0,'Unreadable data in the converted CHD.')
                offset=i*65536
                chunk=buf[:min(65536,logical-offset)]
                raw.update(chunk)
                if offset<DISK_SIZE:
                    digest.update(chunk[:DISK_SIZE-offset])
                if tail_empty and offset+len(chunk)>DISK_SIZE:
                    tail_empty=not chunk[max(0,DISK_SIZE-offset):].strip(b'\0')
        finally:
            lib.chd_close(handle)
    finally:
        os.chdir(previous)
    require(raw.hexdigest()==data_sha1,'Disk data failed SHA1 verification. Check your original CHD.')
    if logical==LARGE_SIZE:
        require((verified_mame and source_id[3]==MAME_SHA1) or
                padded_reference(digest.hexdigest(),logical,tail_empty),
                f'Unrecognized extended CBR1-HA. SHA1 {source_id[3]}, Data SHA1 {data_sha1}. '
                'Please share chdman info output. Do not truncate your disk.')
    else:
        require(digest.hexdigest()==DISK_SHA256,'The converted disk failed the CBR1-HA data check.')

def import_chd(source,tool,tmp,target):
    ident=identity(source)
    logical,hunk,_,combined,codecs=ident
    verified_mame=False
    if logical==LARGE_SIZE and combined==MAME_SHA1:
        print('Checking MAME CBR1-HA data and metadata with chdman...',flush=True)
        result=subprocess.run([tool,'verify','-i',source.resolve(strict=True)],cwd=tmp,
            stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
            creationflags=subprocess.CREATE_NO_WINDOW|subprocess.BELOW_NORMAL_PRIORITY_CLASS)
        # chdman 0.272 can exit successfully after reporting a checksum error.
        require(result.returncode==0 and b'Raw SHA1 verification successful!' in result.stdout
                and b'Overall SHA1 verification successful!' in result.stdout
                and b'Error:' not in result.stdout and identity(source)==ident,
                'MAME CBR1-HA verification failed.')
        verified_mame=True
    if logical==LARGE_SIZE:
        print('Detected 41,110,142,976-byte CHD. Keeping all sectors.',flush=True)
        if hunk==65536 and codecs==b'zlib'+bytes(12):
            shutil.copyfile(source,target)
            return ident,verified_mame
    if hunk==65536 and source.stat().st_size==CHD_BYTES:
        with source.open('rb') as f:
            if hashlib.file_digest(f,'sha256').hexdigest()==CHD_SHA:
                print('Copying verified CBR1-HA CHD without conversion.',flush=True)
                shutil.copyfile(source,target)
                return ident,verified_mame
    print(f'Candidate CHD detected ({hunk:,}-byte blocks). Recompressing a private copy. This can take several minutes.',flush=True)
    reserve(tmp,CHD_BYTES+(1<<30))
    args=[tool,'copy','-i',source.resolve(strict=True),'-o',target,'-hs','65536','-c','zlib','-np','3']
    with subprocess.Popen(args,cwd=tmp,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                          text=True,encoding='utf8',errors='replace',env=dict(os.environ,TEMP=str(tmp),TMP=str(tmp)),
                          creationflags=subprocess.CREATE_NO_WINDOW|subprocess.BELOW_NORMAL_PRIORITY_CLASS) as proc:
        threshold=10
        for line in proc.stdout:
            progress=re.search(r'(\d+)(?:\.\d+)?% complete',line)
            if progress and int(progress[1])>=threshold:
                print(f'CHD conversion: {progress[1]}%',flush=True)
                threshold=int(progress[1])+10
        require(proc.wait()==0,'CHD conversion failed. Check free space and verify your original disk with chdman verify.')
    require(header(target)==65536,'CHD conversion did not produce the required 64 KiB blocks.')
    return ident,verified_mame

def make_chd(image,tool,tmp,target):
    # Sparse .raw is temporary. Keep the original .img.gz and source card read-only.
    import ctypes,msvcrt
    require(tool.is_file() and tool.name.casefold()=='chdman.exe','Ange sökväg till chdman.exe.')
    require(image.is_file(),'Missing raw disk.')
    sparse=tmp/'world.raw'
    empty=bytes(1<<20)
    digest=hashlib.sha1()
    print('Checking the hard disk and creating a sparse file.',flush=True)
    with gzip.open(image,'rb') as src,sparse.open('xb') as data:
        win=ctypes.WinDLL('kernel32',use_last_error=True)
        handle=ctypes.c_void_p(msvcrt.get_osfhandle(data.fileno()))
        if not win.DeviceIoControl(handle,0x900c4,None,0,None,0,ctypes.byref(ctypes.c_ulong()),None):
            raise OSError('Glesa filer stöds inte på den här volymen. Välj en NTFS-målmapp.')
        while chunk:=src.read(len(empty)):
            require(data.tell()+len(chunk)<=DISK_SIZE,'För stor diskavbild.')
            if data.tell()%(256<<20)==0:
                reserve(tmp,CHD_BYTES+(1<<30))
                if data.tell()%(4<<30)==0:print(data.tell()>>30,'GiB read',flush=True)
            digest.update(chunk)
            if chunk==empty:data.seek(len(chunk),1)
            else:data.write(chunk)
        require(data.tell()==DISK_SIZE and digest.hexdigest()==RAW_SHA1,'Fel innehåll i hårddiskavbilden.')
        data.truncate(DISK_SIZE)
    reserve(tmp,CHD_BYTES+(1<<30))
    args=[tool,'createhd','-i',sparse,'-o',target,'-chs','77622,16,63','-hs','65536','-c','zlib','-np','3']
    print('Converting the disk with chdman. This can take a while.',flush=True)
    with (tmp/'chdman.txt').open('xb') as log:
        proc=subprocess.run(args,cwd=tmp,stdin=subprocess.DEVNULL,stdout=log,stderr=subprocess.STDOUT,
                            env=dict(os.environ,TEMP=str(tmp),TMP=str(tmp)),
                            creationflags=subprocess.CREATE_NO_WINDOW|subprocess.BELOW_NORMAL_PRIORITY_CLASS)
    require(proc.returncode==0,'chdman misslyckades. Kontrollera verktyg och ledigt utrymme.')
    header(target)

def prepare(a):
    require(os.name=='nt','Verktyget är avsett för Windows.')
    require(not a.output.exists() and not a.output.is_symlink(),'Målet finns redan. Välj ett nytt mappnamn.')
    parent=a.output.absolute().parent.resolve(strict=True)
    dest=parent/a.output.name
    require(parent.is_dir() and dest.name not in ('.','..',''),'Ogiltigt mål.')
    source=a.dump.resolve(strict=True)
    modules=a.modules.resolve(strict=True)
    require(modules.is_dir(),'Select the modules directory.')
    if a.chd:
        header(a.chd)
    else:
        require(a.chdman.is_file(),'chdman.exe saknas.')
        require(a.raw.is_file(),'Missing raw disk.')
    reserve(parent,CHD_BYTES+(512<<20))
    for name,(size,digest) in MODULES.items():
        path=modules/name
        require(path.is_file() and path.stat().st_size==size,'Saknad modul eller avvikande storlek: '+name)
        with path.open('rb') as f:
            require(hashlib.file_digest(f,'sha256').hexdigest()==digest,'Fel lokal modul: '+name)
    contents=initial_data(source,a.bios)
    with tempfile.TemporaryDirectory(prefix='.cbr2-data-',dir=parent) as t:
        temp=Path(t)
        stage=temp/'data'
        stage.mkdir()
        for key,data in contents.items():
            f=stage/key
            f.parent.mkdir(exist_ok=True)
            with f.open('xb') as out:out.write(data)
        for key in MODULES:
            shutil.copyfile(modules/key,stage/key)
        target=stage/'disk.chd'
        if a.chd:
            source_id,verified_mame=import_chd(a.chd,a.chdman,temp,target)
        else:
            make_chd(a.raw,a.chdman.resolve(strict=True),temp,target)
        header(target)
        print('Verifying SHA-256 checksums.',flush=True)
        records={}
        for path in stage.rglob('*'):
            if not path.is_file():continue
            key=path.relative_to(stage).as_posix()
            with path.open('rb') as stream:
                records[key]=[path.stat().st_size,hashlib.file_digest(stream,'sha256').hexdigest()]
        expected=EXPECTED
        if records['disk.chd']!=[CHD_BYTES,CHD_SHA]:
            require(a.chd and header(target)==65536,'Unexpected output disk format.')
            print('Verifying all logical disk data with the game decoder.',flush=True)
            disk_digest(target,a.decoder,source_id,verified_mame)
            if source_id[0]==LARGE_SIZE:
                # The disk was independently checked above. Bind all remaining files.
                del records['disk.chd']
                expected=SIDECAR_SHA256
            else:
                records['disk.chd']=[DISK_SIZE,DISK_SHA256]
                expected=LOGICAL_EXPECTED
        fingerprint=sha(json.dumps(records,sort_keys=True,separators=(',',':')).encode('ascii'))
        require(len(records)==(61 if expected==SIDECAR_SHA256 else 62) and fingerprint==expected,'Fel innehåll i underlaget. Avbryter.')
        require(not dest.exists(),'Målet skapades under importen.')
        stage.rename(dest)
    print('Verified 62 files.',flush=True)
