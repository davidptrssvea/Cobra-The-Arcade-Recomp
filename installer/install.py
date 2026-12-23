"""Cobra The Arcade RC8. Offline setup helper for a new Windows directory."""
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
def converter():
 p=root/'tools/chdman.exe'
 check(p.is_file() and hashlib.sha256(p.read_bytes()).hexdigest()=='0763c82b38fb0d83f09433f4890de08a5425d82f78f66aa97854ebf794afbf92','Bundled converter missing or damaged. Verify the installer and try again.')
 return p
def main():
 parser=argparse.ArgumentParser(description=__doc__)
 for name in ['dump','bios','output']:parser.add_argument('--'+name,required=True,type=Path)
 disk=parser.add_mutually_exclusive_group(required=True)
 disk.add_argument('--chd',type=Path)
 disk.add_argument('--raw',type=Path)
 parser.add_argument('--portable',action='store_true',help='Create a movable folder without shell integration.')
 args=parser.parse_args()
 target=args.output.absolute()
 check(not os.path.lexists(target) and target.parent.is_dir(),'Choose a new folder under an existing directory.')
 args.chdman=converter()
 args.decoder=root/'app/chdr.dll'
 if args.raw:
  check(args.raw.is_file() and args.raw.name.lower().endswith('.img.gz'),'Select the compressed CBR1-HA disk image (.img.gz).')
 required=50 if args.raw else 5
 check(shutil.disk_usage(target.parent).free>=required*1024**3,f'Free at least {required} GiB on the destination drive.'+(' Alternatively select a prepared CHD (5 GiB).' if args.raw else ''))
 print('Checking the RC8 program files...',flush=True)
 verify(root/'app')
 prep=runpy.run_path(str(root/'prepare.py'))
 gen=runpy.run_path(str(root/'guest-tools/build_guests.py'))
 print('Checking the World Ver. B card, BIOS and disk...',flush=True)
 check(args.bios.is_file() and args.bios.stat().st_size==2097152 and hashlib.sha256(args.bios.read_bytes()).hexdigest()=='5ec8cacdc07583691e12d8260be8359c43980429edd455878508faa5d0644ed0','The BIOS does not match the supported System 256 r27v1602f.8g (2 MiB, uncompressed).')
 args.dump=prep['program_card'](args.dump)
 try:elf=prep['initial_data'](args.dump,args.bios)['CBR2.elf']
 except Exception as ex:raise ValueError('Check your CBR2 World Ver. B program card. Use an original 8,650,752-byte card with ECC, raw or gzip-compressed. A CBR1 card or player save will not work.') from ex
 if args.chd:
  prep['header'](args.chd)
 with tempfile.TemporaryDirectory(dir=target.parent,prefix='CBR2-RC-') as name:
  tmp=Path(name)
  args.modules=tmp/'modules'
  args.output=tmp/'game'
  print('Building solo and linked play from your files. This can take several minutes.',flush=True)
  try:
   gen['build'](elf,args.modules,recomp=root/'tools/ps2_recomp.exe',llvm=root/'tools/llvm-mingw',jobs=3)
  except Exception as ex:raise ValueError('Local compilation failed. Check free space, the Visual C++ x64 runtime and the installer checksum. Use a short local destination path.') from ex
  try:prep['prepare'](args)
  except ValueError as ex:
   if args.chd:raise
   raise ValueError('Check the original CBR1-HA disk image and available disk space.') from ex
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
