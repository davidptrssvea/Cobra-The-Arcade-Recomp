"""Cobra The Arcade RC2. Offline setup helper for a new Windows directory."""
from pathlib import Path
import tempfile,sys,runpy,os,shutil,json,hashlib,argparse
root=Path(__file__).resolve().parent
def check(ok,msg):
 if not ok: raise ValueError(msg)
def verify(folder):
 for n,h in json.loads((root/'manifest.json').read_text()).items():
  p=folder/n
  with p.open('rb') as f:actual=hashlib.file_digest(f,'sha256').hexdigest()
  check(actual==h,'Checksum mismatch in '+n)
def main():
 parser=argparse.ArgumentParser(description=__doc__)
 for name in ['dump','bios','output']:parser.add_argument('--'+name,required=True,type=Path)
 disk=parser.add_mutually_exclusive_group(required=True)
 disk.add_argument('--chd',type=Path)
 disk.add_argument('--chdman',type=Path)
 parser.add_argument('--portable',action='store_true',help='Create a movable folder without shell integration.')
 args=parser.parse_args()
 target=args.output.absolute()
 check(not os.path.lexists(target) and target.parent.is_dir(),'Choose a new folder under an existing directory.')
 check(args.dump.is_dir(),'Select the folder with your CBR2 .bin.gz card.')
 check(len(list(args.dump.glob('*CBR2*.bin.gz')))==1,'Expected exactly one *CBR2*.bin.gz in the dump folder.')
 check(shutil.disk_usage(target.parent).free>=5*1024**3,'Free at least 5 GiB on the destination drive.')
 print('Checking the RC2 program files...',flush=True)
 verify(root/'app')
 prep=runpy.run_path(str(root/'prepare.py'))
 gen=runpy.run_path(str(root/'guest-tools/build_guests.py'))
 print('Checking the World Ver. B card, BIOS and disk...',flush=True)
 try:elf=prep['initial_data'](args.dump,args.bios)['CBR2.elf']
 except Exception as ex:raise ValueError('Check your original World Ver. B memory card and System 256 BIOS r27v1602f.8g.') from ex
 if args.chd:
  try:prep['header'](args.chd)
  except Exception as ex:raise ValueError('The selected disk does not match the supported CBR1-HA CHD v5.') from ex
 else:
  check(args.chdman.is_file() and args.chdman.name.lower()=='chdman.exe','Select chdman.exe from MAME 0.272.')
  check(len(list(args.dump.glob('*.img.gz')))==1,'Expected one .img.gz disk in the dump folder.')
 with tempfile.TemporaryDirectory(dir=target.parent,prefix='CBR2-RC-') as name:
  tmp=Path(name)
  args.modules=tmp/'modules'
  args.output=tmp/'game'
  print('Building solo and linked play from your files. This can take several minutes.',flush=True)
  try:
   gen['build'](elf,args.modules,recomp=root/'tools/ps2_recomp.exe',llvm=root/'tools/llvm-mingw',jobs=3)
  except Exception as ex:raise ValueError('Local compilation failed. Check free space, the Visual C++ x64 runtime and the installer checksum. Use a short local destination path.') from ex
  try:prep['prepare'](args)
  except Exception as ex:raise ValueError('Failed to prepare or verify the disk. Check the original CBR1-HA image, drive space and CHD settings.') from ex
  dest=args.output
  shutil.copytree(root/'app',dest,dirs_exist_ok=True)
  for n in ('cache','screenshots','cards','mc1'): (dest/n).mkdir(exist_ok=True)
  if args.portable:
   (dest/'portable.txt').write_text('Portable installation. Launch CobraLauncher.exe here. Close the game and move this entire folder, including cards and cabinet.ini. Keep it private.\n',encoding='utf-8')
   print('Portable mode selected. Keeping all game files together.',flush=True)
  verify(dest)
  check(not os.path.lexists(target),'Destination already exists.')
  dest.rename(target)
 print('Installation complete. Open CobraLauncher.exe.',flush=True)
if __name__=='__main__':
 try:main()
 except Exception as e:
  print('Setup stopped. '+str(e),flush=True)
  sys.exit(1)
