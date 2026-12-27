"""Build the alternate edition from this release's verified standard package."""
import base64, hashlib, io, json, os, re, shutil, struct, subprocess, sys
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

HERE = Path(__file__).resolve().parent
def check(ok, message):
    if not ok:
        raise ValueError(message)

def sha(b):
    return hashlib.sha256(b).hexdigest()

def patch_code(data, name):
    text = data.decode("utf-8-sig").replace("\r\n", "\n")
    for before, after in json.loads((HERE / (name + ".json")).read_text("utf-8")):
        check(text.count(before) == 1, "Review artwork layout changes in " + name)
        text = text.replace(before, after, 1)
    if name != "launcher" or "AIRPORT_PNG" in text:
        compile(text, name, "exec")
    return text.encode()

def repack(source, changes):
    check(set(changes) <= set(source.namelist()), "Missing program file")
    buf = io.BytesIO()
    with ZipFile(buf, "w", ZIP_DEFLATED, compresslevel=5) as z:
        for n in source.namelist():
            z.writestr(n, changes[n] if n in changes else source.read(n))
    with ZipFile(buf) as z:
        check(z.namelist() == source.namelist() and not z.testzip(), "Invalid payload")
        for n in z.namelist():
            check(z.read(n) == (changes[n] if n in changes else source.read(n)), n)
    return buf.getvalue()

def run(*args):
    subprocess.run(args, check=True, timeout=300)

def resources(exe, folder):
    run("powershell.exe", "-NoProfile", "-NonInteractive", "-File", HERE/"resources.ps1", exe, folder)

def csc(output, *options, console=False):
    compiler = Path(os.environ["SystemRoot"])/"Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    run(compiler, "/nologo", "/target:" + ("exe" if console else "winexe"), "/platform:x64",
        "/optimize+", "/codepage:65001", "/out:"+str(output), "/r:System.Web.Extensions.dll", *options)

def build(exe, repo, tag):
    work = exe.parent
    resources(exe, work)
    src = repo/"installer"
    out = work/("No-Artwork-"+exe.name)
    options = ["/r:System.IO.Compression.dll", "/r:System.IO.Compression.FileSystem.dll", src/"Setup.cs"]
    keys = ["rc"]
    launcher = work/"launcher"
    launcher.mkdir(exist_ok=True)
    for n in ["Arcade.cs","CobraLan.cs","LanMenu.cs","build_launcher.ps1"]:
        shutil.copyfile(src/"launcher"/n, launcher/n)
    script = launcher/"build_launcher.ps1"
    text = script.read_text("utf-8-sig")
    anchor = '$menu (Join-Path $root "Arcade.cs")'
    check(text.count(anchor) == 1, "Review launcher compiler inputs")
    script.write_text(text.replace(anchor,anchor+' (Join-Path $root "Pan.cs")'),encoding="utf-8-sig")
    shutil.copyfile(HERE/"Pan.cs", launcher/"Pan.cs")
    code = patch_code((src/"launcher/Launcher.cs").read_bytes(), "launcher")
    check(b'Cobra No-Artwork' in code and b'Click to add your own image' in code, "Missing edition guard")
    (launcher/"Launcher.cs").write_bytes(code)
    (launcher/"orbit.png").write_bytes(bytes.fromhex("89504e470d0a1a0a0000000d4948445200000001000000010802000000907753de0000000c49444154789c63109250030000900051047c7e930000000049454e44ae426082"))
    run("powershell.exe", "-NoProfile", "-NonInteractive", "-File", launcher/"build_launcher.ps1")
    path = work/"rc"
    with ZipFile(path) as z:
        n = "app/CobraLauncher.exe"
        new = (launcher/"CobraLauncher.exe").read_bytes()
        manifest = z.read("manifest.json")
        old = sha(z.read(n)).encode()
        check(manifest.count(old)==1, "Wrong launcher digest")
        payload = repack(z, {n:new, "manifest.json":manifest.replace(old,sha(new).encode())})
        files = [f[4:] for f in z.namelist() if re.fullmatch(r"app/[^/]+\.(exe|dll)",f)]
        check("CobraLauncher.exe" in files and "CobraWorld.exe" in files, "Missing program files")
    path.write_bytes(payload)
    options.extend(["/resource:"+str(path)+",rc","/win32icon:"+str(launcher/"launcher-assets/arcade.ico")])
    patch = work/"No-Artwork-Cobra-The-Arcade-Update.zip"
    csc(out, *options)
    extracted = work/"check"
    extracted.mkdir(exist_ok=True)
    resources(out, extracted)
    for n in keys:
        check((extracted/n).read_bytes() == (work/n).read_bytes(), "Embedded resource mismatch " + n)
    with ZipFile(path) as z, ZipFile(patch,"w",ZIP_DEFLATED) as w:
        for n in files:
            w.writestr(n,z.read("app/"+n))
        w.writestr("UPDATE.txt", "No-Artwork "+tag+" - extract into your existing installation with the game closed.\r\n")
    with ZipFile(path) as z, ZipFile(patch) as w:
        check(not w.testzip() and all(w.read(n)==z.read("app/"+n) for n in files), "Update mismatch")
    run(out, "--verify-package")

if __name__ == "__main__":
    build(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3])
    print("Verified No-Artwork package")

