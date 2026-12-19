from pathlib import Path
import hashlib
root=Path(__file__).resolve().parent
lines=(root/'SOURCE-SHA256.txt').read_text(encoding='utf-8').splitlines()
for line in lines:
 digest,name=line.split('  ',1)
 p=(root/name).resolve()
 if not p.is_relative_to(root) or not p.is_file():raise SystemExit('Missing or invalid file '+name)
 with p.open('rb') as f:
  if hashlib.file_digest(f,'sha256').hexdigest()!=digest:raise SystemExit('Mismatch in '+name)
print('Verified',len(lines),'source and dependency files.')

