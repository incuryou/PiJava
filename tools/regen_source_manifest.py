#!/usr/bin/env python3
"""P2.2: regenerate SOURCE-MANIFEST.json from the current tree (same inventory policy as package_source.py).
Usage: regen_source_manifest.py --version V --nro PATH ; then verify with verify_source_manifest.py --nro PATH.
Required check in every P2 step delivery (commander ruling, 2026-10-13)."""
import argparse, hashlib, json
from pathlib import Path
import package_source as ps
ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('--root',type=Path,default=Path(__file__).resolve().parents[1])
ap.add_argument('--version',required=True); ap.add_argument('--nro',type=Path,required=True)
ap.add_argument('--out',type=Path,help='new detached output path outside the source tree')
a=ap.parse_args()
if not a.version.strip():
    ap.error("empty source version")
if a.out is None and (a.root/ps.SELF_MANIFEST).is_symlink():
    ap.error("refusing to write through a symlink")
if a.out is not None:
    dest=a.out.resolve()
    if dest==a.root.resolve() or a.root.resolve() in dest.parents:
        ap.error("use a detached output outside --root, or omit --out for in-tree generation")
files=ps.inventory(a.root,source_policy=True)
if not files:
    ap.error("no source files found under --root")
m={'files':{k:ps.metadata(v) for k,v in sorted(files.items())},'inventory_policy':ps.POLICY,
   'nro_sha256':hashlib.sha256(a.nro.read_bytes()).hexdigest(),'version':a.version}
text=json.dumps(m,indent=2,sort_keys=True)+'\n'
if a.out is None:
    (a.root/ps.SELF_MANIFEST).write_text(text, encoding='utf-8')
else:
    # Never overwrite a prior result or mutate the frozen build checkout.
    with a.out.open('x', encoding='utf-8') as out:
        out.write(text)
print('WROTE',len(m['files']),'files version',a.version,'nro',m['nro_sha256'])
