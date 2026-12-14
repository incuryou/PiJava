#!/usr/bin/env python3
"""Reproduce only the reviewed Sprite class; never recompile another API class."""
import argparse,hashlib,json,os,re,shutil,subprocess,tempfile
from pathlib import Path
from generate_library_manifest import matches_reviewed_source

ROOT=Path(__file__).resolve().parents[1]
NAME='javax/microedition/lcdui/game/Sprite.class'
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def describe(path):
    files={p.relative_to(path).as_posix():sha(p) for p in path.rglob('*.class')}
    digest=hashlib.sha256()
    for name,value in sorted(files.items()):digest.update(name.encode('utf-8')+b'\0'+bytes.fromhex(value))
    return {'id':digest.hexdigest(),'files':dict(sorted(files.items()))}

def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--root',type=Path,default=ROOT);parser.add_argument('--javac',default=os.environ.get('JAVAC','javac'));args=parser.parse_args()
    root=args.root.resolve();source=root/'java/javax/microedition/lcdui/game/Sprite.java'
    pin=json.loads((root/'tools/reviewed_sprite_api.json').read_text(encoding='utf-8'))
    if not matches_reviewed_source(source.read_bytes(),pin['source_sha256']):raise SystemExit('Sprite source differs from reviewed contract')
    sets=json.loads((root/'romfs/api-sets.json').read_text(encoding='utf-8'))
    expected=sets['active']['files'].get(NAME)
    if expected!=pin['class_sha256']:raise SystemExit('Sprite active API pin is inconsistent')
    bridge=(root/'src/m3g_gpu_bridge.h').read_text(encoding='utf-8')
    match=re.search(r'\{"javax/microedition/lcdui/game/Sprite","([0-9a-f]{64})"',bridge)
    if not match or match.group(1)!=expected:raise SystemExit('Sprite M3G dependency pin is inconsistent')
    before=describe(root/'romfs/classes');legacy=describe(root/'romfs'/sets['legacy']['directory'])
    if before!=dict(id=sets['active']['id'],files=sets['active']['files']):raise SystemExit('Active API bytes differ from declared set')
    if legacy!=dict(id=sets['legacy']['id'],files=sets['legacy']['files']):raise SystemExit('Legacy API bytes differ; never refresh legacy from active')
    ids=(root/'src/api_sets_generated.h').read_text(encoding='utf-8')
    if 'active_id="'+before['id']+'"' not in ids or 'legacy_id="'+legacy['id']+'"' not in ids:raise SystemExit('Generated API identities are inconsistent')
    build=(root/'build').resolve();build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='sprite-api-',dir=build) as temp:
        out=Path(temp).resolve()
        if out.parent!=build:raise SystemExit('Unexpected temporary compilation directory')
        command=[args.javac,'-source','8','-target','8','-encoding','UTF-8','-bootclasspath',str(root/'romfs/classes'),'-classpath',str(root/'romfs/classes'),'-implicit:none','-d',str(out),str(source)]
        subprocess.run(command,check=True)
        generated=sorted(p.relative_to(out).as_posix() for p in out.rglob('*.class'))
        if generated!=[NAME]:raise SystemExit('Refusing compiler output beyond the single Sprite class')
        compiled=out/NAME
        if sha(compiled)!=expected:raise SystemExit('Compiler output differs from reviewed Sprite bytes; review before rebinding')
        shutil.copyfile(compiled,root/'romfs/classes'/NAME)
    if describe(root/'romfs/classes')!=before or describe(root/'romfs'/sets['legacy']['directory'])!=legacy:raise SystemExit('Class bytes changed unexpectedly during exact rebuild')
    print('PASS Sprite API exact reviewed rebuild:',expected,'; other active and legacy class bytes unchanged')

if __name__=='__main__':main()
