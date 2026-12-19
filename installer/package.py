"""Build a standalone offline installer after build_native.py."""
import hashlib, json, os, subprocess, zipfile
from pathlib import Path
src=Path(__file__).resolve().parent
os.chdir(src.parent)
out=Path('out')
def run(*args):
 subprocess.run(args,check=True)
run('powershell.exe','-NoProfile','-ExecutionPolicy','Bypass','-File',src/'launcher/build_launcher.ps1')
payload=out/'payload.zip'
manifest={}
def local_binary(name):
 # Remove standalone compiler file names in the unsigned build before hashing.
 import re
 data=(out/name).read_bytes()
 for root in {str(Path.cwd()),Path.cwd().as_posix()}:
  pattern=re.compile(re.escape(root.encode())+rb'[\\/][ -~]+(?=\x00)',re.I)
  def redact(m):
   leaf=m[0].replace(bytes([92]),b'/').split(b'/')[-1]
   if not re.fullmatch(rb'[A-Za-z0-9_+.-]+\.(?:cpp|h|c|hpp|inl)',leaf) or data[m.start()-1] or len(leaf)*2>=len(m[0]):
    raise ValueError('Review unexpected path in '+name)
   return leaf.ljust(len(m[0])-len(leaf),bytes(1))+leaf
  data=pattern.sub(redact,data)
 return data
with zipfile.ZipFile(payload,'w',zipfile.ZIP_DEFLATED,compresslevel=5) as z:
 def write(name,data):
  assert name not in z.NameToInfo
  if name.startswith('app/'):manifest[name[4:]]=hashlib.sha256(data).hexdigest()
  z.writestr(name,data)
 with zipfile.ZipFile('dependencies/windows.zip') as deps:
  for n in deps.namelist():write(n,deps.read(n))
 converter=Path('dependencies/chdman.exe').read_bytes()
 if hashlib.sha256(converter).hexdigest()!='0763c82b38fb0d83f09433f4890de08a5425d82f78f66aa97854ebf794afbf92':raise ValueError('Expected the original 0.272 Windows x64 chdman.exe')
 write('tools/chdman.exe',converter)
 for n in ['install.py','prepare.py']:write(n,(src/n).read_bytes())
 for folder in ['guest-tools','app']:
  for p in (src/folder).rglob('*'):
   if not p.is_file() or p.name=='toolchain.json' or '__pycache__' in p.parts:continue
   n=p.relative_to(src).as_posix()
   assert n.startswith(('guest-tools/','app/licenses/','app/resources/fonts/','app/resources/shaders/'))
   write(n,p.read_bytes())
 for n in ['README.md','INSTALL.md']:write('app/'+n,Path(n).read_bytes())
 for n in ['tc4link.dll','CobraWorld.exe']:write('app/'+n,local_binary(n))
 write('app/CobraLauncher.exe',(src/'launcher/CobraLauncher.exe').read_bytes())
 tool=local_binary('ps2_recomp.exe')
 spec=json.loads((src/'guest-tools/toolchain.json').read_bytes())
 spec['ps2_recomp.exe']=hashlib.sha256(tool).hexdigest()
 write('guest-tools/toolchain.json',json.dumps(spec).encode())
 write('tools/ps2_recomp.exe',tool)
 write('manifest.json',json.dumps(manifest).encode())
framework=Path(os.environ['SystemRoot'])/'Microsoft.NET/Framework64/v4.0.30319'
exe=out/'Cobra-The-Arcade-Windows-Setup.exe'
run(framework/'csc.exe','/nologo','/codepage:65001','/target:winexe','/platform:x64','/optimize+',
 '/r:System.Windows.Forms.dll','/r:System.Drawing.dll','/r:System.IO.Compression.dll','/r:System.IO.Compression.FileSystem.dll',
 '/win32icon:installer/launcher/launcher-assets/arcade.ico','/resource:out/payload.zip,rc','/out:'+str(exe),src/'Setup.cs')
run(exe,'--verify-package')
print('Installer verified',exe)

