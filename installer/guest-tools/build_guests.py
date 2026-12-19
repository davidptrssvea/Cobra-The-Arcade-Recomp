"""Bygg privata CBR2 World B-moduler från egen CBR2.elf utan en äldre installation."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import tomllib

HERE = Path(__file__).resolve().parent
HEADERS = HERE / 'include'
ELF = '97837d4a67afd61fecad0823041805cb8fd6c6bf6ffc4cfbd03e556f6cd10cf4'
LOAD = '61876aaebfd02ad8793ac9b887ee01432d91e8f47c896d5e50e8678fa8f34e89'
ANALYSIS = 'd43d16f12ca8b229c2811cf4c2c45a50c92203e3322208a71c26bd753e624b0c'
GENERATED = {
    'ps2_recompiled_functions.cpp': 'd5a5c8ff399bb374e8831c638c10eec7b0256338aeb55c6a0e315663729fa9cf',
    'ps2_recompiled_functions.h': '29d8788045c32b3a6b0c84f1a89b9839b01edbd368e722b9be6a93a1e9d2bd77',
    'ps2_recompiled_stubs.h': 'c4f3ca849029ae6858c73dcb549afe30982db108b04498602ce80f4cd17f443e',
    'register_functions.cpp': '8b782ad8289d56cb53930273766fd1573d26a9a080a5f6c9f18636bca0989ca2',
}
# MinGW LLD includes wall time in COFF and the CodeView directory by default.
# Preserve the two reference build epochs, then require an exact full file hash.
OUTPUT = {
    'vpn3-guest.dll': ('vpn3-guest.dll', 1797337789, 53839872, '84a874dbf8f0a66e7861983fe455c7805fb0b4116834afcf5317f54497b469d3'),
    'cbrpair.dll': ('pair.dll', 1797338555, 54302208, 'ea55b8a5f47ba3a519bbffd43ad53cf46a0ca14142b659d8bdfec3e70a30bbe9'),
}
PAIR_UNIT = 'guest-0097'
COMPILER = 'bin/x86_64-w64-mingw32-clang++.exe'


def require(value, message):
    if not value:
        raise ValueError(message)


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def analyze(elf):
    require(len(elf) == 4918328 and hashlib.sha256(elf).hexdigest() == ELF,
            'CBR2.elf måste vara din förberedda World Ver. B.')
    # Restore the four original LOAD segments, omitting the extra BIOS segment.
    image = bytearray(elf[:4828800])
    struct.pack_into('<H', image, 44, 4)
    image[180:212] = bytes(32)
    require(hashlib.sha256(image).hexdigest() == LOAD, 'Fel CBRLOAD.')
    # The analysis file must describe the boundary between code and data.
    end = 0x37b8c0
    sh = struct.unpack_from('<I', image, 32)[0] + 160
    struct.pack_into('<I', image, sh + 20, end - 0x100000)
    struct.pack_into('<10I', image, sh + 40, 0, 1, 3, end, end - 0xfff00, 0x59ab80 - end, 0, 0, 8, 1)
    require(hashlib.sha256(image).hexdigest() == ANALYSIS, 'Fel analysbild.')
    return image


def tools(recomp, llvm):
    require(os.name == 'nt', 'Bygget kräver Windows x64.')
    recomp, llvm = Path(recomp).resolve(strict=True), Path(llvm).resolve(strict=True)
    spec = json.loads((HERE / 'toolchain.json').read_text(encoding='utf-8'))
    require(recomp.name.lower() == 'ps2_recomp.exe' and sha(recomp) == spec['ps2_recomp.exe'],
            'Fel version av ps2_recomp.exe.')
    for file, digest in spec['llvm-mingw'].items():
        require(sha(llvm / file) == digest, f'Fel LLVM-MinGW 23.1.7-fil {file}.')
    cfg = (HERE / 'guest.toml').read_bytes()
    options = tomllib.loads(cfg.decode('utf-8'))['general']
    require(options['input'] == 'analysis.elf' and options['output'] == 'gen/'
            and options['ghidra_output'] == '', 'Ogiltiga sökvägar i guest.toml.')
    return recomp, llvm / COMPILER, cfg


def command(work, label, *args):
    env = dict(os.environ, TEMP=str(work), TMP=str(work), TMPDIR=str(work))
    for k in ('CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'LIBRARY_PATH', 'CCC_OVERRIDE_OPTIONS',
              'SOURCE_DATE_EPOCH', 'CLANG_CONFIG_FILE_USER_DIR', 'CLANG_CONFIG_FILE_SYSTEM_DIR'):
        env.pop(k, None)
    log = work / (label + '.log')
    with log.open('wb') as out:
        proc = sp.run(args, cwd=work, stdin=sp.DEVNULL, stdout=out, stderr=sp.STDOUT,
                      env=env, creationflags=sp.BELOW_NORMAL_PRIORITY_CLASS | sp.CREATE_NO_WINDOW)
    if proc.returncode:
        with log.open('rb') as src:
            src.seek(max(0, log.stat().st_size - 1700))
            reason = src.read().decode('utf-8', 'replace')
        raise ValueError(f'{label} avbröts med kod {proc.returncode}.\n{reason}')


def write(path, text):
    path.write_text(text, encoding='utf-8')
    return path


def registry(work):
    text = (work / 'gen/register_functions.cpp').read_text(encoding='utf-8')
    rows = re.findall(r'g_ps2RecompiledFunctionTable\[(\d+)\] = (\w+);', text)
    require(rows and len(rows) == text.count('// 0x'), 'Fel i funktionstabellen.')
    code = text[:text.index('namespace {')] + """
namespace {
 struct Mapping { unsigned slot; GuestFunction fn; };
 const Mapping entries[] = {
"""
    code += ''.join('{' + slot + ',' + fn + '},\n' for slot, fn in rows)
    code += """};
 struct Init {
  Init(){ for (auto e: entries) g_ps2RecompiledFunctionTable[e.slot]=e.fn; }
 } init;
}
"""
    return write(work / 'registry.cpp', code)


def sources(work):
    api = runpy.run_path(str(HERE / 'adapters.py'))
    path = work / 'gen/ps2_recompiled_functions.cpp'
    pre, *parts = path.read_text(encoding='utf-8').split('// Function: ')
    groups, routed = {}, []
    for part in parts:
        match = re.search(r'^void (\w+_0x([\da-fA-F]+))\(', part, re.M)
        require(match, 'Okänd funktion i CBR2-översättningen.')
        data = api['route_file_io'](match[1], part)
        if data != part:
            routed.append(match[1])
        groups.setdefault(int(match[2], 16) >> 14, []).append('// Function: ' + data)
    require(len(set(routed)) == len(routed) == 8, 'Fel antal FILEIO-anrop.')
    del parts
    result = []
    for bucket, block in sorted(groups.items()):
        text = api['fix'](pre + ''.join(block)).replace('throw std::runtime_error(', 'portableGuestError(')
        code = api['adapt'](bucket, text)
        unit = write(work / f'guest-{bucket:04x}.cpp', code)
        result.append(unit)
        if unit.stem == PAIR_UNIT:
            pair = work / 'pair'
            pair.mkdir()
            write(pair / unit.name, api['pair'](code))
    result += [registry(work), HEADERS / 'guest_entry.cpp']
    require(len(result) == 161 and sum(p.stem == PAIR_UNIT for p in result) == 1, 'Fel antal källfiler.')
    return result


def normalized(binary, stamp):
    """Set only the two LLD timestamp fields on a freshly linked scratch DLL."""
    data = bytearray(binary)

    def u32(offset):
        return struct.unpack_from('<I', data, offset)[0]

    pe = u32(60)
    opt = pe + 24
    require(data[:2] == b'MZ' and data[pe:pe+6] == b'PE\0\0d\x86'
            and data[opt:opt+2] == b'\x0b\x02' and u32(opt+64) == 0, 'Oväntat DLL-format.')
    sections = struct.unpack_from('<H', data, pe+6)[0]
    table = opt + struct.unpack_from('<H', data, pe+20)[0]
    debug = opt + 112 + 8*6
    rva = u32(debug)
    require(u32(debug+4) == 28, 'Fel antal posthuvuden för CodeView.')
    for index in range(sections):
        section = table + 40*index
        delta = rva - u32(section+12)
        if 0 <= delta <= u32(section+16) - 28:
            base = u32(section+20) + delta
            require(u32(base+12) == 2 and u32(base+4) == u32(pe+8), 'Okänd tidsstämpel från LLD.')
            struct.pack_into('<I', data, base+4, stamp)
            struct.pack_into('<I', data, pe+8, stamp)
            return data
    raise ValueError('Ingen CodeView-katalog i byggd DLL.')


def compile_all(work, compiler, units, jobs):
    def compile_one(src):
        out = (work / 'pair' if src.parent == work / 'pair' else work) / (src.stem + '.obj')
        command(work, src.stem, compiler, '-std=gnu++20', '-msse4.1', '-O2', '-fno-exceptions',
                '-funwind-tables', '-I', HEADERS, '-I', work / 'gen', '-c', src, '-o', out)
        return out

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = [pool.submit(compile_one, src) for src in units]
        try:
            objects = []
            for n, future in enumerate(futures, 1):
                objects.append(future.result())
                if n % 20 == 0:
                    print(f'Compiled {n}/{len(units)}',flush=True)
        finally:
            for future in futures:
                future.cancel()
    pair = compile_one(work / 'pair' / (PAIR_UNIT + '.cpp'))
    return objects, pair


def link(work, compiler, objects, pair):
    stage = work / 'result'
    stage.mkdir()
    for name, (original, stamp, size, digest) in OUTPUT.items():
        items = [pair if name == 'cbrpair.dll' and p.stem == PAIR_UNIT else p for p in objects]
        write(work / 'link.rsp', '\n'.join('"' + p.relative_to(work).as_posix() + '"' for p in items))
        print(f'Linking {name}',flush=True)
        command(work, 'link', compiler, '-shared', '-static', '-o', original, '@link.rsp')
        linked = work / original
        require(linked.stat().st_size == size, f'Oväntad storlek för {name}.')
        final = stage / name
        final.write_bytes(normalized(linked.read_bytes(), stamp))
        actual = sha(final)
        require(actual == digest, f'Fel SHA-256 för {name} ({actual}).')
        linked.unlink()
    return stage


def build(elf, destination, *, recomp, llvm, jobs=3, check=False):
    """Use a fresh destination beside staging. Leave no results on error."""
    image = analyze(elf)
    recomp, compiler, cfg = tools(recomp, llvm)
    require(1 <= jobs <= 3, 'Välj 1–3 parallella kompileringar.')
    if check:
        return
    requested = Path(destination).absolute()
    parent = requested.parent.resolve(strict=True)
    target = parent / requested.name
    require(parent.is_dir() and not os.path.lexists(target), 'Ange en ny målmapp i en befintlig katalog.')
    require(shutil.disk_usage(parent).free >= 2 * 1024**3, 'Minst 2 GiB ledigt utrymme behövs för bygget.')
    with tempfile.TemporaryDirectory(prefix='cbr2-', dir=parent) as tmp:
        work = Path(tmp)
        (work / 'analysis.elf').write_bytes(image)
        (work / 'guest.toml').write_bytes(cfg)
        (work / 'gen').mkdir()
        print('Translating World Ver. B',flush=True)
        command(work, 'translate', recomp, 'guest.toml')
        for file, digest in GENERATED.items():
            require(sha(work / 'gen' / file) == digest, f'Oväntad översättning i {file}.')
        units = sources(work)
        print(f'Building {len(units)} units and linked play',flush=True)
        objects, pair = compile_all(work, compiler, units, jobs)
        stage = link(work, compiler, objects, pair)
        stage.rename(target)
    return target

