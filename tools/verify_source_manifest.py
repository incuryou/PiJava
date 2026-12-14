#!/usr/bin/env python3
"""Check every delivered source file; includes the restored unchanged font dependencies."""
import argparse
import hashlib
import json
from pathlib import Path
import package_source as ps

def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root',type=Path,default=Path(__file__).resolve().parents[1])
    ap.add_argument('--nro',type=Path,help='also compare an explicitly supplied NRO with the release hash')
    ap.add_argument('--manifest', type=Path, help='detached source manifest (outside the source tree)')
    a=ap.parse_args()
    path=a.manifest if a.manifest is not None else a.root/ps.SELF_MANIFEST
    if path.is_symlink():
        raise SystemExit("Refusing a symlink as the source manifest")
    try:
        manifest=json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(manifest,dict) or not isinstance(manifest.get("files"),dict) or not manifest["files"]:
            raise ValueError("source manifest must list at least one file")
        if not isinstance(manifest.get("version"),str) or not manifest["version"].strip():
            raise ValueError("missing source version")
        if "inventory_policy" in manifest and manifest["inventory_policy"]!=ps.POLICY:
            raise ValueError("unsupported inventory policy")
        # Never use manifest names as filesystem paths. Match the same local
        # inventory (including nested RMS packages) as the release generator.
        report=ps.verify_manifest(ps.inventory(a.root,source_policy=True),manifest)
    except (ValueError,OSError) as e:
        raise SystemExit("Source verification failed: "+str(e))
    problems=[kind+": "+name for kind in ("missing","extra","changed") for name in report[kind]]
    if a.nro and (not a.nro.is_file() or digest(a.nro)!=manifest.get("nro_sha256")):
        problems.append('NRO does not match release hash')
    if problems:
        for problem in problems:print(problem)
        raise SystemExit(1)
    print('PASS',manifest['version'],'source files',len(manifest['files']),
          '(manifest itself excluded); NRO checked' if a.nro else '(manifest itself excluded)')
if __name__=='__main__':main()
